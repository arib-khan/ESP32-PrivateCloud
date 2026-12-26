#pragma once

namespace Remote {
void loop();         // starts Tailscale once Wi-Fi is up, then reports changes
void printStatus();
}
