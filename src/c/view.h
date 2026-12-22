#pragma once
#include <pebble.h>
#include "protocol.h"

// What the windows share: each shows content from the phone, or a message instead.

// Names of things, comment text, the line that says whose or what state, and the rest.
#define TITLE_FONT FONT_KEY_GOTHIC_24_BOLD
#define BODY_FONT FONT_KEY_GOTHIC_24
#define LABEL_FONT FONT_KEY_GOTHIC_18_BOLD
#define TEXT_FONT FONT_KEY_GOTHIC_18
#define TITLE_LINE_HEIGHT 24
#define META_HEIGHT 22
#define ROW_PADDING 8
#define ERROR_SIZE 192

#define BACKGROUND_COLOR GColorBlack
#define TEXT_COLOR GColorWhite
#define SELECTION_COLOR GColorDarkCandyAppleRed
#define SELECTION_TEXT_COLOR GColorWhite

typedef enum {
  ViewLoading,
  ViewNoPhone,
  ViewNotConfigured,
  ViewError,
  ViewContent,
} ViewState;

typedef struct View View;

// Must be the first member of each window's own struct, and the window's user data.
struct View {
  ViewState state;
  char error[ERROR_SIZE];
  AppTimer *timer;
  // The kind of message that carries the window's content.
  MessageType answer;
  // Takes ownership of the payload.
  void (*receive)(View *view, char *payload, size_t length);
  // Redraws the window after its state changed.
  void (*update)(View *view);
  // Asks the phone for the window's content.
  void (*request)(View *view);
};

void view_set_state(View *view, ViewState state);
void view_set_error(View *view, const char *message);
void view_refresh(View *view);
void view_retry(View *view);

// For the window handlers: the visible window is refreshed now and then every 30 seconds.
void view_appear(Window *window);
void view_disappear(Window *window);

// Draws the centred message for any state but content, or for empty content.
void view_draw_message(GContext *context, GRect bounds, const View *view,
                       const char *loading_title, const char *error_title,
                       const char *empty_title, const char *empty_message);
