// Arduino entry point of the panel firmware: setup() and loop() hand over to app/app.cpp, and the loop task stack
// size of the board's memory regime (cfg::kLoopTaskStackBytes).  Hardware tests
// (pio test -e waveshare-s3-lcd43-n16r8-test) have their own setup()/loop(); that env leaves this file out
// (build_src_filter in its board.ini, Z-933).

#include <Arduino.h>

#include "app/app.h"
#include "app/app_config.h"

// Stack of the Arduino loop task (read by the Arduino core before it creates loopTask).
SET_LOOP_TASK_STACK_SIZE(cfg::kLoopTaskStackBytes);

// Arduino entry point: hands the start-up to app::setup().
void setup()
{
  app::setup();
}

// Arduino loop: one pass of the application loop (app::loop()).
void loop()
{
  app::loop();
}
