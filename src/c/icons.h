#pragma once
#include <pebble.h>

// The graphics that go with text: small ones on label lines, large ones on message screens.

#define ICON_SIZE 14
#define LARGE_ICON_SIZE 28

typedef enum {
  IconNone,
  IconNeedsInput,
  IconQuality,
  IconInProgress,
  IconReply,
  IconError,
} Icon;

// What a ticket's "id · state" line or a comment's "author · date" line stands for.
Icon icon_for_ticket(const char *label);
Icon icon_for_comment(const char *label);

// The size is ICON_SIZE or LARGE_ICON_SIZE.
void icon_draw(GContext *context, Icon icon, GPoint origin, int16_t size, GColor color);

// A turning arc of LARGE_ICON_SIZE. It keeps redrawing the top window for as long as it is
// being drawn, and so stops by itself once loading ends or another window covers it.
void icon_draw_loading(GContext *context, GPoint origin, GColor color);

// A label line, with an unread dot and an icon before its text. The box limits the text and
// the graphics together. Draws when there is a context, and returns the height of the text.
int16_t label_lay_out(GContext *context, const char *text, Icon icon, bool unread, GRect box,
                      GTextAlignment alignment, GColor color);
