#include "app/application.hpp"

int main(int argc, char** argv) {
  gme::app::Application application;
  return application.run(argc, argv);
}
