#pragma once

#include "paper2_scotland2/shared/logger.hpp"

static constexpr auto logger = Paper::ConstLoggerContext(MOD_ID);

#define MOD_EXPORT extern "C" __attribute__((visibility("default")))
