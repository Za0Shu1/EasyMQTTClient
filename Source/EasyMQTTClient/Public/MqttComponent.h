// Copyright Za0Shu1. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "MqttTypes.h"
#include "MqttComponent.generated.h"

class FMqttClient;

/**
 * UMqttComponent — Blueprint-facing MQTT client.
 *
 * Attach to any Actor to give it MQTT publish/subscribe capability.
 * Each component owns one FMqttClient instance (one broker connection).
 *
 * Usage in Blueprint:
 *   1. Add UMqttComponent to your Actor
 *   2. Configure ConnectionConfig in the Details panel
 *   3. Bind to OnConnected / OnMessageReceived events
 *   4. Call Connect
 *   5. Call Subscribe to listen for topics
 *   6. Call Publish to send messages
 */
UCLASS(ClassGroup = "MQTT", meta = (BlueprintSpawnableComponent, DisplayName = "Easy MQTT Client"))
class EASYMQTTCLIENT_API UMqttComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UMqttComponent();
	virtual ~UMqttComponent() override;

	// ---- UActorComponent overrides ----
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// ---- Blueprint API ----

	/** Configure connection settings. Must call before Connect. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	void Initialize(const FMqttConnectionConfig& InConfig);

	/** Connect to the MQTT broker. Fires OnConnected on success. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	void Connect();

	/** Disconnect from the broker. Fires OnDisconnected. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	void Disconnect();

	/** Returns true if currently connected to the broker. */
	UFUNCTION(BlueprintPure, Category = "MQTT")
	bool IsConnected() const;

	/** Publish a UTF-8 string payload to a topic. Returns message ID (>0) or 0 on failure. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	int32 Publish(const FString& Topic, const FString& Payload, EMqttQoS QoS = EMqttQoS::QoS0, bool bRetain = false);

	/** Publish raw bytes to a topic. Returns message ID (>0) or 0 on failure. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	int32 PublishBytes(const FString& Topic, const TArray<uint8>& Payload, EMqttQoS QoS = EMqttQoS::QoS0, bool bRetain = false);

	/** Subscribe to a topic. Fires OnMessageReceived for each incoming message. Returns message ID. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	int32 Subscribe(const FString& Topic, EMqttQoS QoS = EMqttQoS::QoS0);

	/** Unsubscribe from a topic. Returns message ID. */
	UFUNCTION(BlueprintCallable, Category = "MQTT")
	int32 Unsubscribe(const FString& Topic);

	// ---- Events ----

	/** Fired when successfully connected to the broker. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttConnected OnConnected;

	/** Fired on disconnect (both expected and unexpected). ReasonCode follows MQTT spec. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttDisconnected OnDisconnected;

	/** Fired when a connection attempt fails. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttConnectionFailed OnConnectionFailed;

	/** Fired for every message received on subscribed topics. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttMessageReceived OnMessageReceived;

	/** Fired when a published message is acknowledged by the broker. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttPublishCompleted OnPublishCompleted;

	/** Fired when a subscription is acknowledged. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttSubscribed OnSubscribed;

	/** Fired on fatal errors. */
	UPROPERTY(BlueprintAssignable, Category = "MQTT|Events")
	FOnMqttError OnError;

	// ---- Config (edit in Details panel) ----

	/** Connection configuration. Set before calling Connect (or call Initialize). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Config")
	FMqttConnectionConfig ConnectionConfig;

	/** If true, auto-connect on BeginPlay using ConnectionConfig. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Config")
	bool bAutoConnect = true;

	/** If true, auto-subscribe to these topics after connecting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Config")
	TMap<FString, EMqttQoS> AutoSubscribeTopics;

	// ---- C++ accessor ----

	/** Get the underlying FMqttClient (for C++ callers). */
	FMqttClient* GetClient() const { return Client.Get(); }

private:
	void DoPumpMessages();

	TUniquePtr<FMqttClient> Client;
	bool bInitialized = false;
};
