#pragma once

// wlr-layer-shell-unstable-v1-client-protocol.h uses `namespace` as a parameter
// name in C, which is a C++ keyword. Wrap it cleanly here.
extern "C" {
#define namespace wl_namespace_arg
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#undef namespace
}
