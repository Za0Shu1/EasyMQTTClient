// Copyright Za0Shu1. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "MqttTypes.h"
#include "MqttSubsystem.generated.h"

class FMqttClient;

/**
 * UMqttSubsystem — Global MQTT connection manager.
 *
 * GameInstance-scoped singleton. Use this when you need one MQTT connection
 * shared across multiple Actors / UMG widgets, or when you want to manage
 * multiple named connections.
 *
 * For per-Actor MQTT, use UMqttComponent instead.
 *
 * Usage:
 *   UMqttSubsystem* MQTT = GetGameInstance()->GetSubsystem<UMqttSubsystem>();
 *   MQTT->CreateClient("main", Config);
 *   MQTT->Connect("main");
 *   MQTT->Subscribe("main", "building/+/sensor/#");
 */
UCLASS()
class EASYMQTTCLIENT_API UMqttSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// ---- USubsystem overrides ----
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ---- Client Management ----

	/** Create a named MQTT client. Returns true on success. */
	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	bool CreateClient(const FString& Name, const FMqttConnectionConfig& Config);

	/** Remove a named client (disconnects first). */
	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	void DestroyClient(const FString& Name);

	/** Returns true if a named client exists. */
	UFUNCTION(BlueprintPure, Category = "MQTT|Subsystem")
	bool HasClient(const FString& Name) const;

	// ---- Connection ----

	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	void Connect(const FString& Name);

	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	void Disconnect(const FString& Name);

	UFUNCTION(BlueprintPure, Category = "MQTT|Subsystem")
	bool IsConnected(const FString& Name) const;

	// ---- Publish / Subscribe ----

	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	int32 Publish(const FString& Name, const FString& Topic, const FString& Payload, EMqttQoS QoS = EMqttQoS::QoS0, bool bRetain = false);

	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	int32 Subscribe(const FString& Name, const FString& Topic, EMqttQoS QoS = EMqttQoS::QoS0);

	UFUNCTION(BlueprintCallable, Category = "MQTT|Subsystem")
	int32 Unsubscribe(const FString& Name, const FString& Topic);

	// ---- Tick-driven message pump ----
	void Tick(float DeltaTime);

	// ---- C++ Access ----

	FMqttClient* GetClient(const FString& Name) const;
	const TMap<FString, TUniquePtr<FMqttClient>>& GetAllClients() const { return Clients; }

private:
	TMap<FString, TUniquePtr<FMqttClient>> Clients;
	FDelegateHandle TickDelegateHandle;
};
