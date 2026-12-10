#include "LayoutAgentServer.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HttpPath.h"
#include "HttpServerModule.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "IHttpRouter.h"
#include "LayoutAgentLog.h"
#include "LayoutAgentLogBuffer.h"
#include "LayoutAgentSettings.h"
#include "LayoutAgentTools.h"
#include "McpServer.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace {
	const TCHAR* const McpPath = TEXT("/mcp");

	FString GetOrigin(const FHttpServerRequest& Request) {
		const TArray<FString>* Origins = Request.Headers.Find(TEXT("Origin"));
		return Origins && !Origins->IsEmpty() ? (*Origins)[0] : FString();
	}

	TUniquePtr<FHttpServerResponse> MakeStatusResponse(EHttpServerResponseCodes Code) {
		TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
		Response->Code = Code;
		return Response;
	}

	ULayoutAgentServer* FindServer(const UWorld* World) {
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		return GameInstance ? GameInstance->GetSubsystem<ULayoutAgentServer>() : nullptr;
	}

	FAutoConsoleCommandWithWorldAndArgs StartCommand(
		TEXT("LayoutAgent.Start"),
		TEXT("Starts the layout agent's MCP server (http://localhost:<port>/mcp). Optional argument: the port."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			ULayoutAgentServer* Server = FindServer(World);
			if (!Server) {
				UE_LOGF(LogLayoutAgent, Warning, "LayoutAgent.Start: no game running (start Play first).");
				return;
			}
			Server->Start(Args.IsEmpty() ? 0 : FCString::Atoi(*Args[0]));
		}));

	FAutoConsoleCommandWithWorld StopCommand(
		TEXT("LayoutAgent.Stop"),
		TEXT("Stops the layout agent's MCP server."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) {
			if (ULayoutAgentServer* Server = FindServer(World)) {
				Server->Stop();
			}
		}));
}

void ULayoutAgentServer::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);

	Mcp = MakeShared<FMcpServer>([WeakThis = TWeakObjectPtr<ULayoutAgentServer>(this)]() -> UWorld* {
		const ULayoutAgentServer* Server = WeakThis.Get();
		return Server ? Server->GetGameInstance()->GetWorld() : nullptr;
	});
	LayoutAgentTools::RegisterAll(*Mcp);

	int32 Port = 0;
	FParse::Value(FCommandLine::Get(), TEXT("LayoutAgentPort="), Port);
	if (ULayoutAgentSettings::Get()->bAutoStart || FParse::Param(FCommandLine::Get(), TEXT("LayoutAgent"))) {
		Start(Port);
	}
}

void ULayoutAgentServer::Deinitialize() {
	Stop();
	Mcp.Reset();
	Super::Deinitialize();
}

bool ULayoutAgentServer::Start(int32 Port) {
	Stop();
	if (Port <= 0) {
		Port = ULayoutAgentSettings::Get()->Port;
	}

	// Listeners first: GetHttpRouter only binds the port (and can tell it's taken) once listeners are on. Binds to
	// localhost: HTTPServer's default address ([HTTPServer.Listeners] DefaultBindAddress)
	FHttpServerModule::Get().StartAllListeners();
	Router = FHttpServerModule::Get().GetHttpRouter(Port, /*bFailOnBindFailure*/ true);
	if (!Router) {
		UE_LOGF(LogLayoutAgent, Error, "Layout agent: can't listen on port %d (in use?). Try LayoutAgent.Start <other port>.", Port);
		return false;
	}

	TWeakPtr<FMcpServer> WeakMcp = Mcp;
	RouteHandle = Router->BindRoute(FHttpPath(McpPath), EHttpServerRequestVerbs::VERB_POST,
		FHttpRequestHandler::CreateLambda([WeakMcp](const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete) {
			const TSharedPtr<FMcpServer> Server = WeakMcp.Pin();
			if (!Server) {
				OnComplete(MakeStatusResponse(EHttpServerResponseCodes::ServiceUnavail));
				return true;
			}
			if (!FMcpServer::IsAllowedOrigin(GetOrigin(Request))) {
				UE_LOGF(LogLayoutAgent, Warning, "Layout agent: refused a request from a web page.");
				OnComplete(MakeStatusResponse(EHttpServerResponseCodes::Forbidden));
				return true;
			}
			const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Request.Body.GetData()), Request.Body.Num());
			const FString Body(Converted.Length(), Converted.Get());
			Server->HandleMessage(Body, [OnComplete](int32 HttpStatus, const FString& ResponseBody) {
				if (ResponseBody.IsEmpty()) {
					OnComplete(MakeStatusResponse(static_cast<EHttpServerResponseCodes>(HttpStatus)));
				} else {
					TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(ResponseBody, TEXT("application/json"));
					Response->Code = static_cast<EHttpServerResponseCodes>(HttpStatus);
					OnComplete(MoveTemp(Response));
				}
			});
			return true;
		}));
	// No server-sent event stream (GET) and no sessions to end (DELETE)
	OtherVerbsHandle = Router->BindRoute(FHttpPath(McpPath), EHttpServerRequestVerbs::VERB_GET | EHttpServerRequestVerbs::VERB_DELETE,
		FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback& OnComplete) {
			OnComplete(MakeStatusResponse(EHttpServerResponseCodes::BadMethod));
			return true;
		}));

	if (!RouteHandle.IsValid()) {
		UE_LOGF(LogLayoutAgent, Error, "Layout agent: %ls on port %d is taken (another game window?).", McpPath, Port);
		Stop();
		return false;
	}
	RunningPort = Port;
	// get_log reads the log from now on
	FLayoutAgentLogBuffer::Get().Attach();
	UE_LOGF(LogLayoutAgent, Display, "Layout agent MCP server listening on http://localhost:%d%ls", Port, McpPath);
	return true;
}

void ULayoutAgentServer::Stop() {
	// Only the server that is listening can have taken a call (another game window's failed to bind)
	if (RouteHandle.IsValid()) {
		LayoutAgentTools::CancelPendingCalls(TEXT("The layout agent server stopped."));
	}
	if (Router) {
		if (RouteHandle.IsValid()) {
			Router->UnbindRoute(RouteHandle);
			UE_LOGF(LogLayoutAgent, Display, "Layout agent MCP server stopped.");
		}
		if (OtherVerbsHandle.IsValid()) {
			Router->UnbindRoute(OtherVerbsHandle);
		}
	}
	RouteHandle.Reset();
	OtherVerbsHandle.Reset();
	Router.Reset();
	RunningPort = 0;
	FLayoutAgentLogBuffer::Get().Detach();
}
