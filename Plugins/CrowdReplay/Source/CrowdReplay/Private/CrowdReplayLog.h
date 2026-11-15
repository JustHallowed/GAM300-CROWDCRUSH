#pragma once

#include "Logging/LogMacros.h"

// One category for the module (a static one per .cpp would clash in unity builds)
DECLARE_LOG_CATEGORY_EXTERN(LogCrowdReplay, Log, All);
