#pragma once

#include <memory>

#include "core.hpp"
#include "nsp.hpp"

std::unique_ptr<nsp::Installer> makeSwitchInstaller(ls::Core& core);
