#include "protocol.h"

#define CHUNK_SIZE 512
#define BUFFER_SIZE 1024
#define MAXIMUM_PAYLOAD 32768

static ProtocolReceiver s_receiver;

static struct {
  char *data;
  size_t length;
  size_t received;
  int32_t transfer_id;
} s_incoming;

static struct {
  char *data;
  size_t length;
  size_t offset;
  MessageType type;
  int32_t transfer_id;
} s_outgoing;

typedef struct {
  char *data;
  MessageType type;
} Waiting;

static Waiting s_waiting;
static Waiting s_waiting_seen;

static void discard_incoming(void) {
  free(s_incoming.data);
  s_incoming.data = NULL;
}

static void discard_outgoing(void) {
  free(s_outgoing.data);
  s_outgoing.data = NULL;
}

static size_t outgoing_chunk_length(void) {
  size_t remaining = s_outgoing.length - s_outgoing.offset;
  return remaining < CHUNK_SIZE ? remaining : CHUNK_SIZE;
}

static bool send_chunk(void) {
  DictionaryIterator *iterator;
  if (app_message_outbox_begin(&iterator) != APP_MSG_OK) {
    return false;
  }
  dict_write_int32(iterator, MESSAGE_KEY_Type, s_outgoing.type);
  dict_write_int32(iterator, MESSAGE_KEY_TransferId, s_outgoing.transfer_id);
  dict_write_int32(iterator, MESSAGE_KEY_Length, s_outgoing.length);
  dict_write_int32(iterator, MESSAGE_KEY_Offset, s_outgoing.offset);
  dict_write_data(iterator, MESSAGE_KEY_Data,
                  (const uint8_t *)s_outgoing.data + s_outgoing.offset, outgoing_chunk_length());
  return app_message_outbox_send() == APP_MSG_OK;
}

// Takes ownership of the data.
static void start_sending(MessageType type, char *data) {
  s_outgoing.data = data;
  s_outgoing.length = strlen(data);
  s_outgoing.offset = 0;
  s_outgoing.type = type;
  s_outgoing.transfer_id++;
  if (!send_chunk()) {
    discard_outgoing();
  }
}

static void send_waiting(void) {
  Waiting *next = s_waiting_seen.data ? &s_waiting_seen : &s_waiting;
  if (next->data) {
    char *data = next->data;
    next->data = NULL;
    start_sending(next->type, data);
  }
}

void protocol_send(MessageType type, const char *text) {
  char *data = malloc(strlen(text) + 1);
  if (!data) {
    return;
  }
  strcpy(data, text);
  if (s_outgoing.data) {
    Waiting *waiting = type == MessageSeen ? &s_waiting_seen : &s_waiting;
    free(waiting->data);
    waiting->data = data;
    waiting->type = type;
    return;
  }
  start_sending(type, data);
}

static void outbox_sent(DictionaryIterator *iterator, void *context) {
  s_outgoing.offset += outgoing_chunk_length();
  if (s_outgoing.offset >= s_outgoing.length || !send_chunk()) {
    discard_outgoing();
    send_waiting();
  }
}

static void outbox_failed(DictionaryIterator *iterator, AppMessageResult reason, void *context) {
  discard_outgoing();
  send_waiting();
}

char *protocol_next_field(char **cursor, char separator) {
  char *field = *cursor;
  char *end = strchr(field, separator);
  if (end) {
    *end = '\0';
    *cursor = end + 1;
  } else {
    *cursor = field + strlen(field);
  }
  return field;
}

static void inbox_received(DictionaryIterator *iterator, void *context) {
  Tuple *type = dict_find(iterator, MESSAGE_KEY_Type);
  Tuple *transfer_id = dict_find(iterator, MESSAGE_KEY_TransferId);
  Tuple *length = dict_find(iterator, MESSAGE_KEY_Length);
  Tuple *offset = dict_find(iterator, MESSAGE_KEY_Offset);
  Tuple *data = dict_find(iterator, MESSAGE_KEY_Data);
  if (!type || !transfer_id || !length || !offset || !data) {
    return;
  }

  if (offset->value->int32 == 0) {
    discard_incoming();
    if (length->value->int32 < 0 || length->value->int32 > MAXIMUM_PAYLOAD) {
      return;
    }
    s_incoming.length = length->value->int32;
    s_incoming.received = 0;
    s_incoming.transfer_id = transfer_id->value->int32;
    s_incoming.data = malloc(s_incoming.length + 1);
  }

  // A lost chunk leaves a gap. Drop the whole transfer; the next refresh sends it again.
  if (!s_incoming.data || transfer_id->value->int32 != s_incoming.transfer_id ||
      (size_t)offset->value->int32 != s_incoming.received ||
      data->length > s_incoming.length - s_incoming.received) {
    discard_incoming();
    return;
  }

  memcpy(s_incoming.data + s_incoming.received, data->value->data, data->length);
  s_incoming.received += data->length;
  if (s_incoming.received == s_incoming.length) {
    char *payload = s_incoming.data;
    s_incoming.data = NULL;
    payload[s_incoming.length] = '\0';
    s_receiver(type->value->int32, payload, s_incoming.length);
  }
}

void protocol_init(ProtocolReceiver receiver) {
  s_receiver = receiver;
  app_message_register_inbox_received(inbox_received);
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_open(BUFFER_SIZE, BUFFER_SIZE);
}

void protocol_deinit(void) {
  app_message_deregister_callbacks();
  discard_incoming();
  discard_outgoing();
  free(s_waiting.data);
  s_waiting.data = NULL;
  free(s_waiting_seen.data);
  s_waiting_seen.data = NULL;
}
