#!/usr/bin/env bash
set -euo pipefail
python3 - <<'PY'
import re
from pathlib import Path

source = Path("workspace/all/audiomon/audiomon.c").read_text()

def body(name):
    start = re.search(rf"^static (void|bool) {name}\(", source, re.M).start()
    return source[start:source.index("\n}\n", start) + 2]

# publish_sink_state() reads current_route, so it must be set first
for name, route in (("route_to_speaker", "ROUTED_DEFAULT"),
                    ("route_to_bluetooth", "ROUTED_BLUETOOTH"),
                    ("route_to_usb", "ROUTED_USB")):
    b = body(name)
    assert b.index(f"current_route = {route};") < b.index("publish_sink_state();"), name

# A route whose audio config could not be written has not switched
for name in ("route_to_bluetooth", "route_to_usb"):
    b = body(name)
    assert b.index("return false;") < b.index("current_route ="), name

# A disconnect forgets its own sink and lets the route decision pick the next one
for name, gone in (("handle_bt_disconnected", "ROUTED_BLUETOOTH"),
                   ("handle_interfaces_removed", "ROUTED_BLUETOOTH"),
                   ("handle_usb_audio_disconnected", "ROUTED_USB")):
    b = body(name)
    assert f"reroute_after_disconnect({gone});" in b, name
    assert "current_route = " not in b, name
# Only the stored card's remove event may drop the USB sink
udev = body("process_udev_events")
assert "strcmp(card, current_usb_card) == 0" in udev, "process_udev_events"
print("audiomon disconnect routing checks passed")
PY
