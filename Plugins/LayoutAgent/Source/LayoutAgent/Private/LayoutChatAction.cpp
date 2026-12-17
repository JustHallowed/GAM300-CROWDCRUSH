#include "LayoutChatAction.h"

#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Kismet/GameplayStatics.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace {
	// A reply can wait on a whole run_simulation
	constexpr float ChatTimeoutSeconds = 900.f;

	TSharedRef<FJsonValueObject> MakeChatMessage(const TCHAR* Role, const FString& Content) {
		TSharedRef<FJsonObject> Message = MakeShared<FJsonObject>();
		Message->SetStringField(TEXT("role"), Role);
		Message->SetStringField(TEXT("content"), Content);
		return MakeShared<FJsonValueObject>(Message);
	}
}

ULayoutChatAction* ULayoutChatAction::AskLayoutChatbot(UObject* WorldContextObject, const FString& Prompt, const FString& Model, const FString& BaseUrl) {
	ULayoutChatAction* Action = NewObject<ULayoutChatAction>();
	Action->Prompt = Prompt;
	Action->Model = Model;
	Action->BaseUrl = BaseUrl;
	if (const UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(WorldContextObject)) {
		Action->History = GameInstance->GetSubsystem<ULayoutChatHistory>();
	}
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

void ULayoutChatAction::Activate() {
	if (!History.IsValid()) {
		Finish(false, TEXT("No game is running."));
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Messages = History->Messages;
	Messages.Add(MakeChatMessage(TEXT("user"), Prompt));

	TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("model"), Model);
	Body->SetArrayField(TEXT("messages"), Messages);
	Body->SetBoolField(TEXT("stream"), false);
	FString BodyText;
	FJsonSerializer::Serialize(Body, TJsonWriterFactory<>::Create(&BodyText));

	const TSharedRef<IHttpRequest> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(BaseUrl / TEXT("api/chat"));
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetContentAsString(BodyText);
	Request->SetTimeout(ChatTimeoutSeconds);
	Request->SetActivityTimeout(ChatTimeoutSeconds);	// Nothing arrives until the tools are done
	Request->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected) {
		if (!bConnected || !Response) {
			Finish(false, TEXT("No answer. Is layout_chatbot.py --serve running?"));
			return;
		}
		TSharedPtr<FJsonObject> Json;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Json);
		const TSharedPtr<FJsonObject>* Message = nullptr;
		FString Content;
		if (Json && Json->TryGetObjectField(TEXT("message"), Message) && (*Message)->TryGetStringField(TEXT("content"), Content)) {
			// Only answered prompts are remembered
			if (History.IsValid()) {
				History->Messages.Add(MakeChatMessage(TEXT("user"), Prompt));
				History->Messages.Add(MakeChatMessage(TEXT("assistant"), Content));
			}
			Finish(true, Content);
			return;
		}
		FString Error;
		if (!Json || !Json->TryGetStringField(TEXT("error"), Error)) {
			Error = FString::Printf(TEXT("Unexpected reply (HTTP %d)."), Response->GetResponseCode());
		}
		Finish(false, Error);
	});
	Request->ProcessRequest();
}

void ULayoutChatAction::Finish(bool bOk, const FString& Text) {
	(bOk ? OnReply : OnError).Broadcast(Text);
	SetReadyToDestroy();
}
