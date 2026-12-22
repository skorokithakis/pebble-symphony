#pragma once
#include <pebble.h>

// A window that shows one comment of a ticket, a section at a time.

// The owner is "ticket id|server stamp", as the ticket list names it. A NULL comment follows
// the latest reply and leads to the ticket's actions; "description" is the ticket's
// description. The reader frees itself when its window leaves the stack.
Window *reader_create(const char *owner, const char *comment_id,
                      void (*open_actions)(const char *owner));
