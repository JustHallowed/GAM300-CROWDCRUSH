#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UWorld;

/** What a tool returns: a JSON object (sent to the agent as text), optionally an image, or an error message. */
struct LAYOUTAGENT_API FLayoutAgentToolResult {
	bool bError = false;
	TSharedPtr<FJsonObject> Json;	// Sent as one text item, condensed
	FString Text;	// Sent as a text item if set (the error message for errors)
	TArray<uint8> Png;	// Sent as an image item if set

	static FLayoutAgentToolResult Ok(TSharedPtr<FJsonObject> Json);
	static FLayoutAgentToolResult Error(const FString& Message);
};

/** Called once when a tool has finished, possibly frames later (run_simulation). Game thread only. */
using FLayoutAgentToolDone = TFunction<void(FLayoutAgentToolResult&&)>;

/** What a tool does. Args are the call's arguments (never null). Must call Done exactly once. */
using FLayoutAgentToolRun = TFunction<void(UWorld& World, const FJsonObject& Args, FLayoutAgentToolDone Done)>;

/** One MCP tool. */
struct LAYOUTAGENT_API FLayoutAgentTool {
	FString Name;
	FString Description;
	TSharedPtr<FJsonObject> InputSchema;	// JSON Schema of the arguments (an "object" schema)
	FLayoutAgentToolRun Run;
};

/**
 * The Model Context Protocol (MCP) over JSON-RPC: initialize, ping, tools/list and tools/call, for the tools added with
 * AddTool. Knows nothing about HTTP: ULayoutAgentServer passes it request bodies, the tests call HandleMessage directly.
 * No sessions and no server-sent events: every request gets one plain JSON response.
 */
class LAYOUTAGENT_API FMcpServer {
public:
	/** GetWorld: the world tools act on, or null if there is none right now (tools/call then fails). */
	explicit FMcpServer(TFunction<UWorld*()> InGetWorld);

	void AddTool(FLayoutAgentTool&& Tool);
	const TArray<FLayoutAgentTool>& GetTools() const { return Tools; }

	/**
	 * Handles one JSON-RPC message (the body of a POST). Respond is called once, maybe frames later (a tool still
	 * running), with the HTTP status and the JSON response; for notifications the response is empty (HTTP 202).
	 */
	using FRespond = TFunction<void(int32 HttpStatus, const FString& ResponseBody)>;
	void HandleMessage(const FString& Body, FRespond Respond);

	/** MCP protocol versions it speaks, newest first. An initialize asking for another one gets the newest. */
	static const TArray<FString>& GetSupportedProtocolVersions();

	/**
	 * A request's Origin header is allowed: empty (an MCP client, not a web page) or a localhost page. Anything else may
	 * be a web page in the user's browser posting to localhost (DNS rebinding), which the MCP spec says to refuse.
	 */
	static bool IsAllowedOrigin(const FString& Origin);

private:
	TSharedPtr<FJsonObject> HandleInitialize(const FJsonObject* Params) const;
	TSharedPtr<FJsonObject> HandleToolsList() const;
	void HandleToolsCall(const FJsonObject* Params, TFunction<void(TSharedPtr<FJsonObject> Result, int32 ErrorCode, const FString& ErrorMessage)> Reply);

	TFunction<UWorld*()> GetWorld;
	TArray<FLayoutAgentTool> Tools;
};
