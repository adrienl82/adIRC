// SPDX-License-Identifier: GPL-3.0-or-later
#include "spellbackend.h"

// Built without a spell checker (Hunspell not found): no spell checking
std::unique_ptr<SpellBackend> SpellBackend::createSystem()
{
    return nullptr;
}
