#include "McpServer.h"

#include "Engine/World.h"
#include "LayoutAgentLog.h"
#include "Misc/Base64.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace {
	// JSON-RPC error codes
	constexpr int32 ParseError = -32700;
	constexpr int32 InvalidRequest = -32600;
	constexpr int32 MethodNotFound = -32601;
	constexpr int32 InvalidParams = -32602;

	constexpr int32 HttpOk = 200;
	constexpr int32 HttpAccepted = 202;
	constexpr int32 HttpBadRequest = 400;

	FString ToJsonString(const TSharedRef<FJsonObject>& Object) {
		FString Out;
		FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
		return Out;
	}

	FString MakeResponse(const TSharedPtr<FJsonValue>& Id, const TSharedPtr<FJsonObject>& Result) {
		TSharedRef<FJsonObject> Response = MakeShared<FJsonObject>();
		Response->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		Response->SetField(TEXT("id"), Id ? Id : MakeShared<FJsonValueNull>());
		Response->SetObjectField(TEXT("result"), Result ? Result : MakeShared<FJsonObject>());
		return ToJsonString(Response);
	}

	FString MakeErrorResponse(const TSharedPtr<FJsonValue>& Id, int32 Code, const FString& Message) {
		TSharedRef<FJsonObject> Error = MakeShared<FJsonObject>();
		Error->SetNumberField(TEXT("code"), Code);
		Error->SetStringField(TEXT("message"), Message);
		TSharedRef<FJsonObject> Response = MakeShared<FJsonObject>();
		Response->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		Response->SetField(TEXT("id"), Id ? Id : MakeShared<FJsonValueNull>());
		Response->SetObjectField(TEXT("error"), Error);
		return ToJsonString(Response);
	}

	// A tools/call result: the tool's JSON as text, its text, its image, and isError
	TSharedPtr<FJsonObject> MakeToolCallResult(const FLayoutAgentToolResult& Result) {
		TArray<TSharedPtr<FJsonValue>> Content;
		auto AddText = [&Content](const FString& Text) {
			TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("type"), TEXT("text"));
			Item->SetStringField(TEXT("text"), Text);
			Content.Add(MakeShared<FJsonValueObject>(Item));
		};
		if (!Result.Text.IsEmpty()) {
			AddText(Result.Text);
		}
		if (Result.Json) {
			AddText(ToJsonString(Result.Json.ToSharedRef()));	// Condensed: indentation would cost the agent tokens
		}
		if (!Result.Png.IsEmpty()) {
			TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("type"), TEXT("image"));
			Item->SetStringField(TEXT("data"), FBase64::Encode(Result.Png));
			Item->SetStringField(TEXT("mimeType"), TEXT("image/png"));
			Content.Add(MakeShared<FJsonValueObject>(Item));
		}
		if (Content.IsEmpty()) {
			AddText(TEXT("Done."));
		}

		TSharedRef<FJsonObject> CallResult = MakeShared<FJsonObject>();
		CallResult->SetArrayField(TEXT("content"), Content);
		CallResult->SetBoolField(TEXT("isError"), Result.bError);
		return CallResult;
	}
}

FLayoutAgentToolResult FLayoutAgentToolResult::Ok(TSharedPtr<FJsonObject> Json) {
	FLayoutAgentToolResult Result;
	Result.Json = MoveTemp(Json);
	return Result;
}

FLayoutAgentToolResult FLayoutAgentToolResult::Error(const FString& Message) {
	FLayoutAgentToolResult Result;
	Result.bError = true;
	Result.Text = Message;
	return Result;
}

FMcpServer::FMcpServer(TFunction<UWorld*()> InGetWorld) : GetWorld(MoveTemp(InGetWorld)) {}

void FMcpServer::AddTool(FLayoutAgentTool&& Tool) {
	check(Tool.Run && Tool.InputSchema);
	Tools.Add(MoveTemp(Tool));
}

bool FMcpServer::IsAllowedOrigin(const FString& Origin) {
	if (Origin.IsEmpty()) {
		return true;	// Not a web page
	}
	FString Host;
	if (!Origin.Split(TEXT("://"), nullptr, &Host)) {
		return false;
	}
	if (Host.StartsWith(TEXT("["))) {
		Host.Split(TEXT("]"), &Host, nullptr);	// [::1]:port
		Host += TEXT("]");
	} else {
		Host.Split(TEXT(":"), &Host, nullptr);	// Drop the port
	}
	return Host == TEXT("localhost") || Host == TEXT("127.0.0.1") || Host == TEXT("[::1]");
}

const TArray<FString>& FMcpServer::GetSupportedProtocolVersions() {
	static const TArray<FString> Versions = { TEXT("2025-11-25"), TEXT("2025-06-18"), TEXT("2025-03-26"), TEXT("2024-11-05") };
	return Versions;
}

void FMcpServer::HandleMessage(const FString& Body, FRespond Respond) {
	TSharedPtr<FJsonObject> Message;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Message) || !Message) {
		Respond(HttpBadRequest, MakeErrorResponse(nullptr, ParseError, TEXT("The body isn't a JSON object (batches aren't supported).")));
		return;
	}

	const TSharedPtr<FJsonValue> Id = Message->TryGetField(TEXT("id"));
	FString Method;
	if (!Message->TryGetStringField(TEXT("method"), Method)) {
		if (Message->HasField(TEXT("result")) || Message->HasField(TEXT("error"))) {
			Respond(HttpAccepted, FString());	// A response from the client (we never send requests): nothing to answer
		} else {
			Respond(HttpBadRequest, MakeErrorResponse(Id, InvalidRequest, TEXT("A request needs a method.")));
		}
		return;
	}

	// No id: a notification (notifications/initialized, notifications/cancelled...), which gets no response
	if (!Id) {
		Respond(HttpAccepted, FString());
		return;
	}

	const TSharedPtr<FJsonObject>* ParamsPtr = nullptr;
	Message->TryGetObjectField(TEXT("params"), ParamsPtr);
	const FJsonObject* Params = ParamsPtr ? ParamsPtr->Get() : nullptr;

	if (Method == TEXT("initialize")) {
		Respond(HttpOk, MakeResponse(Id, HandleInitialize(Params)));
	} else if (Method == TEXT("ping")) {
		Respond(HttpOk, MakeResponse(Id, MakeShared<FJsonObject>()));
	} else if (Method == TEXT("tools/list")) {
		Respond(HttpOk, MakeResponse(Id, HandleToolsList()));
	} else if (Method == TEXT("tools/call")) {
		HandleToolsCall(Params, [Id, Respond](TSharedPtr<FJsonObject> Result, int32 ErrorCode, const FString& ErrorMessage) {
			Respond(HttpOk, Result ? MakeResponse(Id, Result) : MakeErrorResponse(Id, ErrorCode, ErrorMessage));
		});
	} else {
		Respond(HttpOk, MakeErrorResponse(Id, MethodNotFound, FString::Printf(TEXT("Unknown method '%s'."), *Method)));
	}
}

TSharedPtr<FJsonObject> FMcpServer::HandleInitialize(const FJsonObject* Params) const {
	// The client's version if we speak it, otherwise our newest (the client then decides whether to go on)
	FString Requested;
	if (Params) {
		Params->TryGetStringField(TEXT("protocolVersion"), Requested);
	}
	const TArray<FString>& Supported = GetSupportedProtocolVersions();
	const FString& Version = Supported.Contains(Requested) ? Requested : Supported[0];

	TSharedRef<FJsonObject> ToolsCapability = MakeShared<FJsonObject>();
	ToolsCapability->SetBoolField(TEXT("listChanged"), false);
	TSharedRef<FJsonObject> Capabilities = MakeShared<FJsonObject>();
	Capabilities->SetObjectField(TEXT("tools"), ToolsCapability);

	TSharedRef<FJsonObject> ServerInfo = MakeShared<FJsonObject>();
	ServerInfo->SetStringField(TEXT("name"), TEXT("crowdcrush-layout-agent"));
	ServerInfo->SetStringField(TEXT("version"), TEXT("1.0"));

	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("protocolVersion"), Version);
	Result->SetObjectField(TEXT("capabilities"), Capabilities);
	Result->SetObjectField(TEXT("serverInfo"), ServerInfo);
	Result->SetStringField(TEXT("instructions"), TEXT(
		"Builds and tests Singapore MRT station layouts in the running CrowdCrush game, through its layout editor. "
		"Units: metres and degrees; Z is up; an object's location is the point it stands on (bottom centre). "
		"Start with get_layout and list_object_types. Agents walk only on Floor objects (or the level's floor) covered by the navmesh; "
		"walls, pillars, barriers and boxes block them. Spawners send agents through their steps (walk to a waypoint by NAME or a random member of a SET, then end = despawn). "
		"A station can also be built from a floorplan drawing with import_floorplan. "
		"When a new station's layout is finished (before run_simulation and save_layout), call fit_floor so the level's 300 x 300 m "
		"default platform fits the layout. Call it again if you later build outside it. "
		"After building, run validate_layout, then run_simulation and get_metrics; capture_view shows the layout from above. "
		"heatmap_settings and navmesh_settings change what the heatmap measures and where agents may walk. "
		"Changes appear live in the user's editor and can be undone there."));
	return Result;
}

TSharedPtr<FJsonObject> FMcpServer::HandleToolsList() const {
	TArray<TSharedPtr<FJsonValue>> ToolList;
	for (const FLayoutAgentTool& Tool : Tools) {
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("name"), Tool.Name);
		Entry->SetStringField(TEXT("description"), Tool.Description);
		Entry->SetObjectField(TEXT("inputSchema"), Tool.InputSchema);
		ToolList.Add(MakeShared<FJsonValueObject>(Entry));
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("tools"), ToolList);
	return Result;
}

void FMcpServer::HandleToolsCall(const FJsonObject* Params, TFunction<void(TSharedPtr<FJsonObject>, int32, const FString&)> Reply) {
	FString Name;
	if (!Params || !Params->TryGetStringField(TEXT("name"), Name)) {
		Reply(nullptr, InvalidParams, TEXT("tools/call needs params.name."));
		return;
	}
	const FLayoutAgentTool* Tool = Tools.FindByPredicate([&Name](const FLayoutAgentTool& Candidate) { return Candidate.Name == Name; });
	if (!Tool) {
		Reply(nullptr, InvalidParams, FString::Printf(TEXT("Unknown tool '%s'."), *Name));
		return;
	}

	const TSharedPtr<FJsonObject>* ArgsPtr = nullptr;
	Params->TryGetObjectField(TEXT("arguments"), ArgsPtr);
	const TSharedRef<FJsonObject> Args = ArgsPtr && *ArgsPtr ? ArgsPtr->ToSharedRef() : MakeShared<FJsonObject>();

	// Failures of the tool itself (bad arguments, nothing open) are results with isError, which the agent can read and fix
	UWorld* World = GetWorld ? GetWorld() : nullptr;
	if (!World) {
		Reply(MakeToolCallResult(FLayoutAgentToolResult::Error(TEXT("The game has no world right now (loading?). Try again in a moment."))), 0, FString());
		return;
	}

	UE_LOGF(LogLayoutAgent, Verbose, "tools/call %ls", *Name);
	// Done may be called after this returns; Args is kept alive for tools that read it later
	Tool->Run(*World, *Args, [Reply, Args](FLayoutAgentToolResult&& Result) {
		Reply(MakeToolCallResult(Result), 0, FString());
	});
}
