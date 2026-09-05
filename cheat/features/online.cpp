#include "features.h"

// Off by default. Forcing the client to report Online while the network is
// actually down is a real behaviour change, not a cosmetic one: flows that wait
// on a server response can sit there instead of failing over to offline mode.
bool features::online::enabled = false;
