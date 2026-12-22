#pragma once
#include <pebble.h>

// Opens the screens that answer the latest reply's questions, one at a time, and then
// review the answers. The owner is "ticket id|server stamp".
void questions_open(const char *owner);
