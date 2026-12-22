#pragma once
#include <pebble.h>
#include "icons.h"
#include "view.h"

#define PAGE_MAXIMUM_CHOICES 32

// The body of a window that scrolls text, with buttons and touch, or shows a message.

typedef struct Page Page;

typedef struct {
  // Select was pressed, or the screen was tapped.
  void (*select)(void *context);
  // The user scrolled on past an end: -1 before the start, 1 after the end. May be NULL.
  void (*past_end)(void *context, int direction);
  // Back was pressed, or swiped. May be NULL, to close the window as usual.
  void (*back)(void *context);
} PageHandlers;

typedef enum {
  PageTop,
  PageEnd,
  PageSamePosition,
} PagePosition;

// Create in the window's load handler. The page takes over the window's buttons and touch.
Page *page_create(Window *window, const PageHandlers *handlers, void *context);
void page_destroy(Page *page);

// For the window's appear and disappear handlers.
void page_appear(Page *page);
void page_disappear(Page *page);

// The strings must stay valid until the next call.
void page_show_text(Page *page, const char *heading, Icon icon, const char *body,
                    const char *footer, PagePosition position);

// Text followed by things to choose from. Up and down move between them, and select calls
// the handler for the one marked, which page_selected_choice names. A tap chooses directly.
// The array and its strings must stay valid until the next call.
void page_show_choices(Page *page, const char *heading, const char *body,
                       const char *const *choices, uint16_t count, uint16_t selected,
                       PagePosition position);
uint16_t page_selected_choice(const Page *page);

// The view and titles must stay valid too.
void page_show_message(Page *page, const View *view, const char *loading_title,
                       const char *error_title);
