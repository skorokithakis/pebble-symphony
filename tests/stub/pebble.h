// The parts of the Pebble SDK that src/c/protocol.c uses, so that it can run on the host.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { MESSAGE_KEY_Type, MESSAGE_KEY_TransferId, MESSAGE_KEY_Length, MESSAGE_KEY_Offset,
       MESSAGE_KEY_Data, KEY_COUNT };

typedef union { uint8_t data[1024]; int32_t int32; } TupleValue;
typedef struct { bool present; uint16_t length; TupleValue value[1]; } Tuple;
typedef struct { Tuple tuples[KEY_COUNT]; } DictionaryIterator;
typedef enum { APP_MSG_OK, APP_MSG_BUSY } AppMessageResult;

Tuple *dict_find(DictionaryIterator *iterator, uint32_t key);
void dict_write_int32(DictionaryIterator *iterator, uint32_t key, int32_t value);
void dict_write_data(DictionaryIterator *iterator, uint32_t key, const uint8_t *data, uint16_t length);
AppMessageResult app_message_outbox_begin(DictionaryIterator **iterator);
AppMessageResult app_message_outbox_send(void);

typedef void (*InboxHandler)(DictionaryIterator *iterator, void *context);
typedef void (*FailureHandler)(DictionaryIterator *iterator, AppMessageResult reason, void *context);
void app_message_register_inbox_received(InboxHandler handler);
void app_message_register_outbox_sent(InboxHandler handler);
void app_message_register_outbox_failed(FailureHandler handler);
void app_message_open(uint32_t inbox_size, uint32_t outbox_size);
void app_message_deregister_callbacks(void);
