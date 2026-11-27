#pragma once

// Built-in object classes of the CLU_ZWAVE_2 identity: the CLU virtual classes (clu_objects) and the TF-Bus module
// classes (modules_objects).  A new class = its directory and one call in clu_builtin.cpp.  Split from clu_registry so
// that an image without the CLU class set (GATE ALARM, docs/gate-alarm/alarm.md 1.3) leaves this library out.
// Call from one thread, before the first OBJECT:new: from the grenton task or from a native test.
// Invariant: the built-in classes are registered at most once (clu_registry records register_classes as done).

#include <cstddef>

#include "clu_registry.h"

namespace clu_builtin
{

// Registers every built-in class plugin and module descriptor in the runtime catalogue (not idempotent by itself:
// call through register_all).  Returns false when the catalogue refuses one.
bool register_classes();

// Registers register_classes as the first extra of the CLU identity, then the `n` functions of `extra` (each at most
// once, clu_registry::register_all).  Returns false when `extra` is null with n > 0 (nothing registered) or a
// registration was refused.
bool register_all(const clu_registry::Registration *extra, std::size_t n);

} // namespace clu_builtin
