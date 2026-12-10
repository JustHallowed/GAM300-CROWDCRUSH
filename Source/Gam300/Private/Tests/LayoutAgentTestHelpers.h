#pragma once

// Calling the layout agent's tools in tests: a server for a test world, one tools/call exchange, and reading what came back

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "EngineUtils.h"
#include "LayoutAgentTools.h"
#include "LayoutEditorSystem.h"
#include "McpServer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SpawnerWaypoint.h"

namespace LayoutAgentTests {
	/** One JSON-RPC exchange: the HTTP status and the parsed response (null for an empty one, or no answer yet). */
	struct FExchange {
		int32 Status = 0;
		TSharedPtr<FJsonObject> Response;
	};

	/** Sends Body; the exchange fills in when the server answers (at once, except for run_simulation) */
	inline TSharedRef<FExchange> SendAsync(FMcpServer& Server, const FString& Body) {
		TSharedRef<FExchange> Exchange = MakeShared<FExchange>();
		Server.HandleMessage(Body, [Exchange](int32 Status, const FString& ResponseBody) {
			Exchange->Status = Status;
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ResponseBody), Exchange->Response);
		});
		return Exchange;
	}

	inline FExchange Send(FMcpServer& Server, const FString& Body) {
		return *SendAsync(Server, Body);
	}

	inline FString ToolCallBody(const FString& Name, const FString& ArgsJson) {
		return FString::Printf(TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"%s\",\"arguments\":%s}}"), *Name, *ArgsJson);
	}

	/** A server for World with every tool */
	inline TUniquePtr<FMcpServer> MakeServer(UWorld* World) {
		TUniquePtr<FMcpServer> Server = MakeUnique<FMcpServer>([World]() { return World; });
		LayoutAgentTools::RegisterAll(*Server);
		return Server;
	}

	/** What a tools/call returned: whether it answered with a result, isError, and the tool's JSON (its last text item) or message. */
	struct FToolCall {
		bool bAnswered = false;
		bool bIsError = false;
		TSharedPtr<FJsonObject> Json;
		FString Text;
	};

	inline FToolCall ReadToolCall(const FExchange& Exchange) {
		FToolCall Call;
		const TSharedPtr<FJsonObject>* Result = nullptr;
		if (!Exchange.Response || !Exchange.Response->TryGetObjectField(TEXT("result"), Result)) {
			return Call;
		}
		Call.bAnswered = true;
		(*Result)->TryGetBoolField(TEXT("isError"), Call.bIsError);
		for (const TSharedPtr<FJsonValue>& Item : (*Result)->GetArrayField(TEXT("content"))) {
			if (Item->AsObject()->GetStringField(TEXT("type")) == TEXT("text")) {
				Call.Text = Item->AsObject()->GetStringField(TEXT("text"));
			}
		}
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Call.Text), Call.Json);
		return Call;
	}

	inline FToolCall CallTool(FMcpServer& Server, const FString& Name, const FString& ArgsJson = TEXT("{}")) {
		return ReadToolCall(Send(Server, ToolCallBody(Name, ArgsJson)));
	}

	/** True if the call answered with an error result (a failed tool, not a protocol error or no answer) */
	inline bool FailedWithError(const FToolCall& Call) {
		return Call.bAnswered && Call.bIsError;
	}

	/** Answered without an error, with JSON */
	inline bool Succeeded(const FToolCall& Call) {
		return Call.bAnswered && !Call.bIsError && Call.Json;
	}

	inline FVector ReadVector(const FJsonObject& Json, const TCHAR* Field) {
		const TArray<TSharedPtr<FJsonValue>>& Values = Json.GetArrayField(Field);
		return FVector(Values[0]->AsNumber(), Values[1]->AsNumber(), Values.Num() > 2 ? Values[2]->AsNumber() : 0.0);
	}

	/** The object with this id or waypoint name in get_layout's list, or null */
	inline TSharedPtr<FJsonObject> FindInLayout(FMcpServer& Server, const FString& Id) {
		const FToolCall Layout = CallTool(Server, TEXT("get_layout"));
		if (Layout.Json) {
			for (const TSharedPtr<FJsonValue>& Object : Layout.Json->GetArrayField(TEXT("objects"))) {
				if (Object->AsObject()->GetStringField(TEXT("id")) == Id || Object->AsObject()->GetStringField(TEXT("name")) == Id) {
					return Object->AsObject();
				}
			}
		}
		return nullptr;
	}

	/** The id of the Index-th object place_objects placed, or empty */
	inline FString PlacedId(const FToolCall& Call, int32 Index) {
		const TArray<TSharedPtr<FJsonValue>>* Placed = nullptr;
		return Call.Json && Call.Json->TryGetArrayField(TEXT("placed"), Placed) && Placed->IsValidIndex(Index)
			? (*Placed)[Index]->AsObject()->GetStringField(TEXT("id")) : FString();
	}

	/** The layout object whose list name is Id, or null */
	inline const FLayoutObject* FindLayoutObject(const ULayoutEditorSystem& Layout, const FString& Id) {
		return Layout.GetObjects().FindByPredicate([&Id](const FLayoutObject& Object) { return Object.Name == Id; });
	}

	/** The id the layout gives Actor (its list name), or empty */
	inline FString GetObjectIdOf(UWorld& World, const AActor* Actor) {
		const ULayoutEditorSystem* Layout = World.GetSubsystem<ULayoutEditorSystem>();
		const int32 Index = Layout ? Layout->FindObject(Actor) : INDEX_NONE;
		return Index != INDEX_NONE ? Layout->GetObjects()[Index].Name : FString();
	}

	/** The spawner registered under Name, or null */
	inline ASpawnerWaypoint* FindSpawner(UWorld* World, const FString& Name) {
		for (TActorIterator<ASpawnerWaypoint> It(World); It; ++It) {
			if (It->GetWaypointName() == Name) {
				return *It;
			}
		}
		return nullptr;
	}
}
