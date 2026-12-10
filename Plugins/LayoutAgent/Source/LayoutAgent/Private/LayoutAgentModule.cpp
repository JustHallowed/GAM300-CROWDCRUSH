#include "Modules/ModuleManager.h"
#include "LayoutAgentLog.h"
#include "LayoutAgentLogBuffer.h"

DEFINE_LOG_CATEGORY(LogLayoutAgent);

class FLayoutAgentModule : public FDefaultModuleImpl {
public:
	virtual void ShutdownModule() override {
		// get_log's buffer must be off GLog before the module (and the buffer) go
		FLayoutAgentLogBuffer::Get().Detach();
	}
};

IMPLEMENT_MODULE(FLayoutAgentModule, LayoutAgent)
