# Symphony for Pebble

Read and answer your Symphony tickets from a Pebble Time 2 or Pebble Round 2.

[Symphony](https://symphony.stavros.io) is free software that runs your coding
agent on tickets, in a sandbox, on your own machine. You answer the agent's
replies as ticket comments.

You need your own Symphony server. Your phone sends ticket requests and replies
to that server, and the app has no hosted service of its own.

Voice replies use Pebble's built-in dictation. It can send your audio to an
external speech service to turn it into text.

| Ticket list | Reply | Actions | Question |
|---|---|---|---|
| ![Ticket list](screenshots/emery_1_tickets.png) | ![Latest reply](screenshots/emery_2_reply.png) | ![Action menu](screenshots/emery_3_actions.png) | ![Question](screenshots/emery_4_question.png) |
| ![Ticket list, round](screenshots/gabbro_1_tickets.png) | ![Latest reply, round](screenshots/gabbro_2_reply.png) | ![Action menu, round](screenshots/gabbro_3_actions.png) | ![Question, round](screenshots/gabbro_4_question.png) |

## What it does

- Lists tickets that are in Needs Input or QA, then the ones in progress.
- Opens a ticket at the agent's latest reply, with every older comment one menu away.
- Replies by voice or with a canned reply.
- Answers the agent's question cards one at a time, and shows you the exact
  comment before it goes out.
- Marks tickets done, parks them, starts QA and stops the agent, when the server
  allows it.

Buttons and touch both work.

## Setup

1. In Symphony's `config.yaml`, set `webui.api_token`.
2. Serve Symphony over HTTPS with a certificate your phone trusts. Plain HTTP is
   refused.
3. If a sign-in proxy sits in front of Symphony, let `OPTIONS` requests under
   `/api/v1` through without signing in. The connection test needs that.
4. In the Pebble phone app, open Symphony's settings. Enter the URL (for example
   `https://symphony.example.com`) and the token, press "Test connection", then
   save.

Canned replies are set on the same page, one per line. The defaults are
`approved` and `Yes, continue`.

The token stays on your phone. It's never sent to the watch, and the settings
page never gets it back, so the token field is blank when you reopen it:

- Leave it blank to keep the saved token.
- If you change the URL, enter the token again.
- To test the connection again, type the token first.

## Limits

- Only Pebble Time 2 (`emery`) and Pebble Round 2 (`gabbro`).
- A question with more than 29 options can only be answered by voice. The options
  stay readable in the reply.
- Greek, Cyrillic, Chinese and other non-Latin text needs a matching language
  pack on the watch. Without one you'll see boxes. Emoji and most symbols show as
  `?`.
- Images and attachments show as file names.
- Leaving the questions (Back on the first one, or closing the app) throws your
  answers away. So does Back on a reply that failed to send.
- Back does nothing while something is being sent, for up to 30 seconds.
- If Done, Park, Start QA or Stop works but the server's answer gets lost, the
  retry says it's no longer allowed. Check the ticket list.
- A very large set of questions (over 32 KB of text) won't load on the watch.
- Changing the server URL in the settings closes whatever is open on the watch
  and returns to the ticket list. Unsent drafts are lost.
- If an answer to questions gets lost on the way back and the agent has already
  replied, retrying says nothing was sent this time. Read the reply first.
- No new tickets, notifications or search.

## Build

You need the Pebble tool with SDK 4.44, and Node.js.

```sh
npm install
pebble build
npm test
```

The package ends up in `build/`, named after the folder you cloned into
(`build/pebble-symphony.pbw` for a default clone).

## Install

With the developer connection turned on in the Pebble phone app:

```sh
pebble install --phone <phone IP> build/pebble-symphony.pbw
```

## Test on a real watch before publishing

The app works on a real watch with a real server. The emulator only simulates
dictation, so check these on a Time 2 and a Round 2 before publishing a new
version:

- The settings page opens in the phone app, and "Test connection" works against
  your server.
- After saving, the ticket list loads. Reopen the settings: the token field is
  blank, and saving again keeps the connection.
- Change the URL and save without a token: the watch says it has no settings.
- Voice reply, canned reply and question answers arrive correctly in Symphony.
- Touch scrolling, tapping and swiping back.
- Non-Latin text with a language pack installed.
- Turning Bluetooth off shows "No phone", and it recovers afterwards.
- A server on your local network, if you use one.

## Publish

This goes live immediately, and a new app is created as Listed. There is no
review queue: pebble-tool 5.5.0 ignores `--is-published` and always publishes.
You can change the visibility afterwards in the developer dashboard.

`pebble publish` builds the package itself, under a name that depends on the
folder.

```sh
pebble login
pebble publish \
  --non-interactive \
  --name "Symphony for Pebble" \
  --version 1.0.0 \
  --description "$(cat store/description.txt)" \
  --category tools \
  --source https://github.com/skorokithakis/pebble-symphony \
  --icon-small store/icon_small.png \
  --icon-large store/icon_large.png \
  --screenshots screenshots/*.png
```

`tools` is the store's "Tools & Utilities" category.

After publishing, check that all ten screenshots are on the listing, because the
tool can retry without them if the store rejects them.

## Mock server

`scripts/mock_symphony.py` serves invented tickets over HTTPS with a throwaway
certificate. `AGENTS.md` explains how to run the emulator against it.

## Licence

AGPL-3.0. See `LICENSE`.
