#pragma once
#include <pebble.h>

// Opens the menu of what can be done with a ticket. The owner is "ticket id|server stamp",
// which keeps anything from being sent to another server than the ticket came from.
void actions_open(const char *owner);

void actions_deinit(void);

// Shows the system's dictation screen, and calls back with what the user accepted.
typedef void (*Dictated)(const char *text, void *context);
void actions_dictate(Dictated dictated, void *context);

// Closes the dictation screen, if it is open, without a callback.
void actions_cancel_dictation(void);

// Sends the reviewed answers to the questions of one reply, unless a newer one has arrived.
void actions_send_answers(const char *reply_id, const char *text);
