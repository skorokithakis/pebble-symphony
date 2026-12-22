#pragma once
#include <pebble.h>

// Numbers shared with src/pkjs/messaging.js.
typedef enum {
  MessageRefresh = 1,
  MessageTickets = 2,
  MessageNotConfigured = 3,
  MessageError = 4,
  MessageReadComment = 5,
  MessageComment = 6,
  MessageListHistory = 7,
  MessageHistory = 8,
  MessageListMenu = 9,
  MessageMenu = 10,
  MessageListCanned = 11,
  MessageCanned = 12,
  MessagePerform = 13,
  MessagePerformed = 14,
  MessageListCards = 15,
  MessageCards = 16,
  MessageCompose = 17,
  MessageReview = 18,
  MessageSeen = 19,
  MessageServerChanged = 20,
  // Sent by screens that have nothing to fetch, so that they too learn of a server change.
  MessageCheck = 21,
} MessageType;

#define FIELD_SEPARATOR '\x1f'
#define RECORD_SEPARATOR '\x1e'

// The receiver owns the NUL-terminated payload and must free it.
typedef void (*ProtocolReceiver)(MessageType type, char *payload, size_t length);

void protocol_init(ProtocolReceiver receiver);

// Copies the text, and sends it in as many AppMessages as it needs. While another message
// is being sent it waits, and a newer one replaces it: only the latest request matters.
// MessageSeen waits separately, so that no request replaces it.
void protocol_send(MessageType type, const char *text);

// Returns the field at the cursor, ends it in place and moves the cursor past it.
char *protocol_next_field(char **cursor, char separator);

void protocol_deinit(void);
