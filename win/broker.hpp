// Client side of the privilege split. The GUI and CLI run as the normal user; raw disk reads are delegated to
// apfsbridge-helper.exe, a minimal elevated process (one UAC prompt, on first raw-disk access).
#pragma once
#include <string>

namespace apfsbridge {

bool isProcessElevated();

// If this process is not elevated, route raw-device opens through the elevated helper. Call once at startup.
// No UAC prompt happens here; it happens lazily, the first time a physical drive is actually opened.
void installBrokerIfNeeded();

// Last helper-start failure text (e.g. "Administrator permission was declined"), for display.
std::string brokerLastError();

} // namespace apfsbridge
