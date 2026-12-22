# Symphony for Pebble

A C watch app (`src/c`) and a PebbleKit JS phone script (`src/pkjs`). The phone
does the HTTP, sorting and text cleanup. The watch displays and sends intents.

**Never put a real server hostname or API token in the repository**, including in
tests, screenshots, docs and logs. Use `https://symphony.example.com` in examples
and the mock server's invented data everywhere else.

The API token must never reach the watch or a log.

## Commands

```sh
npm install
pebble build      # build/<folder name>.pbw
pebble doctor     # platform-specific mistakes
npm test          # needs a host C compiler
```

## Emulator

Start the mock server, then run its printed `export PYTHONPATH=...` line in the
shell that starts the emulator, so the emulator trusts its certificate.

```sh
scripts/mock_symphony.py

export PYTHONPATH=/tmp/mock-symphony/python
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy   # on a machine with no display
pebble install --emulator emery                      # or gabbro
BROWSER="scripts/emulator_settings.py %s &" pebble emu-app-config --emulator emery --file scripts/emulator_settings.py
pebble screenshot --emulator emery --no-open screenshot.png
pebble transcribe "a dictated reply" --emulator emery   # run before "Reply by voice"
```

The Pebble tool logs whatever a settings page returns. So the emulator has no
settings page, and `scripts/emulator_settings.py` only ever supplies the mock's
dummy settings. Never add a way to type a credential there. Run `pebble kill`
before switching platforms. The mock's scenarios and test tickets are described at the top of the
script.
