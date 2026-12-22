#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""Gives an emulator the mock server's settings, in place of the settings page.

The Pebble tool logs whatever a settings page returns, so there is nothing here to type a
real credential into. The tool runs this script as its browser:

    BROWSER="scripts/emulator_settings.py %s &" \\
        pebble emu-app-config --emulator emery --file scripts/emulator_settings.py
"""

import json
import sys
import time
from urllib.error import URLError
from urllib.parse import parse_qs, quote, urlsplit
from urllib.request import urlopen

SETTINGS = {
    "SymphonyUrl": {"value": "https://localhost:8443"},
    "ApiToken": {"value": "mock-token"},
    "CannedReplies": {"value": "approved\nYes, continue"},
}


def main() -> None:
    return_to = parse_qs(urlsplit(sys.argv[1]).query)["return_to"][0]
    url = return_to + quote(json.dumps(SETTINGS))
    # The tool only starts listening after it has started the browser.
    for _ in range(50):
        try:
            urlopen(url).close()
            return
        except URLError:
            time.sleep(0.2)
    sys.exit("The Pebble tool did not take the settings.")


if __name__ == "__main__":
    main()
