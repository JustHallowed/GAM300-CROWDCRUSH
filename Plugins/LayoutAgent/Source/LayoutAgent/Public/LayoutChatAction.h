#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "LayoutChatAction.generated.h"

class FJsonValue;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FLayoutChatResult, const FString&, Text);

/** The conversation so far, kept while the game runs (it survives level loads). */
UCLASS()
class LAYOUTAGENT_API ULayoutChatHistory : public UGameInstanceSubsystem {
	GENERATED_BODY()

public:
	TArray<TSharedPtr<FJsonValue>> Messages;

	/** Starts a new conversation. */
	UFUNCTION(BlueprintCallable, Category = "Layout Chat")
	void ClearChat() { Messages.Reset(); }
};

/** Blueprint node "Ask Layout Chatbot": sends a prompt to layout_chatbot.py --serve and waits for the reply. */
UCLASS()
class LAYOUTAGENT_API ULayoutChatAction : public UBlueprintAsyncActionBase {
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintAssignable)
	FLayoutChatResult OnReply;

	UPROPERTY(BlueprintAssignable)
	FLayoutChatResult OnError;

	UFUNCTION(BlueprintCallable, Category = "Layout Chat", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject"))
	static ULayoutChatAction* AskLayoutChatbot(UObject* WorldContextObject, const FString& Prompt,
		const FString& Model = TEXT("qwen3"), const FString& BaseUrl = TEXT("http://127.0.0.1:8000"));

	virtual void Activate() override;

private:
	void Finish(bool bOk, const FString& Text);

	TWeakObjectPtr<ULayoutChatHistory> History;
	FString Prompt;
	FString Model;
	FString BaseUrl;
};
