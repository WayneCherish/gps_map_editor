#!/usr/bin/env bash
# 把瓦片金字塔镜像到 map/basemap/tiles/{z}/{x}/{y}.png，供离线使用。
#
# 用法：
#   ./map/basemap/fetch_tiles.sh                 # 默认 z12-19
#   GME_TILE_MAX_ZOOM=17 ./map/basemap/fetch_tiles.sh
#   GME_TILE_SERVICE=http://127.0.0.1:28080 ./map/basemap/fetch_tiles.sh
#   GME_TILE_EXTENT="lon0 lat0 lon1 lat1" ...   # 覆盖默认范围
#
# 下载完成后写 map/basemap/manifest.yaml 记录状态；已存在的瓦片会跳过，
# 可随时重跑补全。服务返回 404 的瓦片记为 unavailable（实际覆盖范围小于
# index.html 声明的 extent），只有网络/解码类错误才计入 failed。
set -uo pipefail
cd "$(dirname "$0")"

SERVICE="${GME_TILE_SERVICE:-http://172.16.11.101:28080}"
MIN_ZOOM="${GME_TILE_MIN_ZOOM:-12}"
MAX_ZOOM="${GME_TILE_MAX_ZOOM:-19}"
PARALLEL="${GME_TILE_PARALLEL:-8}"
# 与 map/basemap/index.html 中的 maxExtent 保持一致。
EXTENT="${GME_TILE_EXTENT:-121.728515625 31.05293398570515 121.904296875 31.203404950917392}"

TILE_ROOT="tiles"
LIST=".tile_list.txt"
FAILED=".tile_failed.txt"
# 服务返回 404 的瓦片会记录在此，重跑时跳过；服务补充数据后删掉本文件再跑。
MISSING=".tile_unavailable.txt"
rm -f "$LIST" "$FAILED"

range_for_zoom() {
  python3 - "$1" $EXTENT <<'PY'
import math
import sys

z = int(sys.argv[1])
lon0, lat0, lon1, lat1 = (float(value) for value in sys.argv[2:6])


def tile_x(lon):
    return int((lon + 180.0) / 360.0 * (1 << z))


def tile_y(lat):
    return int((1.0 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2.0 * (1 << z))


x0, x1 = sorted((tile_x(lon0), tile_x(lon1)))
y0, y1 = sorted((tile_y(lat0), tile_y(lat1)))
print(x0, x1, y0, y1)
PY
}

expected=0
for z in $(seq "$MIN_ZOOM" "$MAX_ZOOM"); do
  read -r x0 x1 y0 y1 < <(range_for_zoom "$z")
  count=$(( (x1 - x0 + 1) * (y1 - y0 + 1) ))
  expected=$(( expected + count ))
  echo "z$z: x $x0-$x1, y $y0-$y1 -> $count tiles"
  for x in $(seq "$x0" "$x1"); do
    for y in $(seq "$y0" "$y1"); do
      printf '%s %s %s\n' "$z" "$x" "$y"
    done
  done >> "$LIST"
done

fetch_one() {
  local z="$1" x="$2" y="$3" out code
  out="$TILE_ROOT/$z/$x/$y.png"
  if [ -s "$out" ]; then return 0; fi
  mkdir -p "$TILE_ROOT/$z/$x"
  code=$(curl -sS -o "$out.tmp" -w '%{http_code}' --connect-timeout 3 --max-time 20 \
      --retry 2 "$SERVICE/tiles/$z/$x/$y.png?v=2" 2>/dev/null) || code=000
  if [ "$code" = "200" ] && [ -s "$out.tmp" ]; then
    mv "$out.tmp" "$out"
    return 0
  fi
  rm -f "$out.tmp"
  if [ "$code" = "404" ]; then
    printf '%s/%s/%s\n' "$z" "$x" "$y" >> "$MISSING"
  else
    printf '%s/%s/%s code=%s\n' "$z" "$x" "$y" "$code" >> "$FAILED"
  fi
}
export -f fetch_one
export SERVICE TILE_ROOT FAILED MISSING

echo "downloading $expected tiles from $SERVICE (parallel $PARALLEL) ..."
# 跳过上次已确认 404 的瓦片，避免每次重跑都重新探测。
if [ -s "$MISSING" ]; then
  awk 'NR==FNR{skip[$0]=1; next} {key=$1"/"$2"/"$3; if (!(key in skip)) print}' \
    "$MISSING" "$LIST" > "$LIST.filtered"
  mv "$LIST.filtered" "$LIST"
fi
pending=$(wc -l < "$LIST")
echo "pending: $pending (skipped known 404)"
xargs -a "$LIST" -n 3 -P "$PARALLEL" bash -c 'fetch_one "$@"' _

if [ -s "$MISSING" ]; then
  sort -u "$MISSING" -o "$MISSING"
fi

present=0
bytes=0
for z in $(seq "$MIN_ZOOM" "$MAX_ZOOM"); do
  if [ -d "$TILE_ROOT/$z" ]; then
    count=$(find "$TILE_ROOT/$z" -name '*.png' | wc -l)
    present=$(( present + count ))
    bytes=$(( bytes + $(du -sb "$TILE_ROOT/$z" | cut -f1) ))
  fi
done
failed=0
if [ -f "$FAILED" ]; then
  failed=$(wc -l < "$FAILED")
fi
unavailable=0
if [ -f "$MISSING" ]; then
  # 只统计本次 zoom 范围内的 404，避免把历史层级混进来。
  unavailable=$(awk -F/ -v lo="$MIN_ZOOM" -v hi="$MAX_ZOOM" \
    '$1 >= lo && $1 <= hi' "$MISSING" | wc -l)
fi

{
  echo "# 本地瓦片镜像状态，由 fetch_tiles.sh 生成，请勿手工编辑。"
  echo "status: $([ "$failed" -eq 0 ] && echo complete || echo partial)"
  echo "source: \"$SERVICE/tiles/{z}/{x}/{y}.png?v=2\""
  echo "extent: [$(echo "$EXTENT" | awk '{printf "%s, %s, %s, %s", $1, $2, $3, $4}')]"
  echo "zoom: {min: $MIN_ZOOM, max: $MAX_ZOOM}"
  echo "layout: tiles/{z}/{x}/{y}.png"
  echo "tiles_expected: $expected"
  echo "tiles_present: $present"
  echo "tiles_unavailable: $unavailable"
  echo "tiles_failed: $failed"
  echo "bytes: $bytes"
  echo "updated_at: \"$(date -u +%Y-%m-%dT%H:%M:%SZ)\""
  echo "usage: \"export GME_TILE_DIR=$(pwd)/tiles\""
} > manifest.yaml

rm -f "$LIST"
echo "done: $present present, $unavailable unavailable (404), $failed failed, $(numfmt --to=iec "$bytes" 2>/dev/null || echo "$bytes bytes")"
if [ "$failed" -ne 0 ]; then
  echo "transient failures are listed in map/basemap/.tile_failed.txt; rerun to retry"
  exit 1
fi
