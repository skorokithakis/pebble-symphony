// Runs the watch's protocol code on the host. Arguments are either `send TEXT`, which
// prints the AppMessages the watch would send, `queue`, which sends several messages while
// the first is still on its way, or `receive`, which reads AppMessages in
// the same format from standard input and prints the text the watch reassembles.
// Each line is: type transfer_id length offset data_in_hex.
#include <stdio.h>
#include "../src/c/protocol.h"

static DictionaryIterator s_outbox;
static bool s_outbox_pending;
static InboxHandler s_inbox_received;
static InboxHandler s_outbox_sent;

Tuple *dict_find(DictionaryIterator *iterator, uint32_t key) {
  return iterator->tuples[key].present ? &iterator->tuples[key] : NULL;
}
void dict_write_int32(DictionaryIterator *iterator, uint32_t key, int32_t value) {
  iterator->tuples[key] = (Tuple){.present = true, .length = 4};
  iterator->tuples[key].value->int32 = value;
}
void dict_write_data(DictionaryIterator *iterator, uint32_t key, const uint8_t *data, uint16_t length) {
  iterator->tuples[key] = (Tuple){.present = true, .length = length};
  memcpy(iterator->tuples[key].value->data, data, length);
}
AppMessageResult app_message_outbox_begin(DictionaryIterator **iterator) {
  memset(&s_outbox, 0, sizeof(s_outbox));
  *iterator = &s_outbox;
  return s_outbox_pending ? APP_MSG_BUSY : APP_MSG_OK;
}
AppMessageResult app_message_outbox_send(void) {
  s_outbox_pending = true;
  return APP_MSG_OK;
}
void app_message_register_inbox_received(InboxHandler handler) { s_inbox_received = handler; }
void app_message_register_outbox_sent(InboxHandler handler) { s_outbox_sent = handler; }
void app_message_register_outbox_failed(FailureHandler handler) {}
void app_message_open(uint32_t inbox_size, uint32_t outbox_size) {}
void app_message_deregister_callbacks(void) {}

static void received(MessageType type, char *payload, size_t length) {
  printf("%d %s", type, payload);
  free(payload);
}

int main(int argument_count, char **arguments) {
  protocol_init(received);
  if (strcmp(arguments[1], "receive") != 0) {
    if (strcmp(arguments[1], "send") == 0) {
      protocol_send(MessageRefresh, arguments[2]);
    } else {
      protocol_send(MessageRefresh, "first");
      protocol_send(MessageSeen, "seen");
      protocol_send(MessageReadComment, "replaced");
      protocol_send(MessageListMenu, "latest");
    }
    while (s_outbox_pending) {
      Tuple *tuples = s_outbox.tuples;
      printf("%d %d %d %d ", tuples[MESSAGE_KEY_Type].value->int32,
             tuples[MESSAGE_KEY_TransferId].value->int32, tuples[MESSAGE_KEY_Length].value->int32,
             tuples[MESSAGE_KEY_Offset].value->int32);
      for (int index = 0; index < tuples[MESSAGE_KEY_Data].length; index++) {
        printf("%02x", tuples[MESSAGE_KEY_Data].value->data[index]);
      }
      printf("\n");
      s_outbox_pending = false;
      s_outbox_sent(&s_outbox, NULL);
    }
  } else {
    int type, transfer_id, length, offset;
    static char hex[4096];
    while (scanf("%d %d %d %d %4095s", &type, &transfer_id, &length, &offset, hex) == 5) {
      DictionaryIterator message = {0};
      uint8_t data[1024];
      size_t size = strlen(hex) / 2;
      for (size_t index = 0; index < size; index++) {
        sscanf(hex + 2 * index, "%2hhx", &data[index]);
      }
      dict_write_int32(&message, MESSAGE_KEY_Type, type);
      dict_write_int32(&message, MESSAGE_KEY_TransferId, transfer_id);
      dict_write_int32(&message, MESSAGE_KEY_Length, length);
      dict_write_int32(&message, MESSAGE_KEY_Offset, offset);
      dict_write_data(&message, MESSAGE_KEY_Data, data, size);
      s_inbox_received(&message, NULL);
    }
  }
  protocol_deinit();
  return 0;
}
