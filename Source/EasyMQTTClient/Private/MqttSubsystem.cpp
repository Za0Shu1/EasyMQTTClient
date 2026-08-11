// Copyright Za0Shu1. All Rights Reserved.

#include "MqttSubsystem.h"
#include "MqttClient.h"
#include "EasyMQTTClient.h"
#include "Engine/GameInstance.h"

void UMqttSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttSubsystem] Initialized"));
}

void UMqttSubsystem::Deinitialize()
{
	// Disconnect all clients
	for (auto& Pair : Clients)
	{
		if (Pair.Value)
		{
			UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttSubsystem] Deinitialize — disconnecting client '%s'"), *Pair.Key);
			Pair.Value->Disconnect();
		}
	}
	Clients.Empty();

	Super::Deinitialize();
}

// ============================================================================
// Client Management
// ============================================================================

bool UMqttSubsystem::CreateClient(const FString& Name, const FMqttConnectionConfig& Config)
{
	if (Clients.Contains(Name))
	{
		UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttSubsystem] Client '%s' already exists — destroying old instance"), *Name);
		Clients.Remove(Name);
	}

	TUniquePtr<FMqttClient> NewClient = MakeUnique<FMqttClient>();
	if (!NewClient->Initialize(Config))
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttSubsystem] Failed to create client '%s'"), *Name);
		return false;
	}

	Clients.Add(Name, MoveTemp(NewClient));
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttSubsystem] Created client '%s' -> %s:%d"), *Name, *Config.Host, Config.Port);
	return true;
}

void UMqttSubsystem::DestroyClient(const FString& Name)
{
	if (auto* Found = Clients.Find(Name))
	{
		(*Found)->Disconnect();
		Clients.Remove(Name);
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttSubsystem] Destroyed client '%s'"), *Name);
	}
}

bool UMqttSubsystem::HasClient(const FString& Name) const
{
	return Clients.Contains(Name);
}

// ============================================================================
// Connection
// ============================================================================

void UMqttSubsystem::Connect(const FString& Name)
{
	if (auto* Client = GetClient(Name))
	{
		Client->Connect();
	}
}

void UMqttSubsystem::Disconnect(const FString& Name)
{
	if (auto* Client = GetClient(Name))
	{
		Client->Disconnect();
	}
}

bool UMqttSubsystem::IsConnected(const FString& Name) const
{
	if (auto* Client = const_cast<UMqttSubsystem*>(this)->GetClient(Name))
	{
		return Client->IsConnected();
	}
	return false;
}

// ============================================================================
// Publish / Subscribe
// ============================================================================

int32 UMqttSubsystem::Publish(const FString& Name, const FString& Topic, const FString& Payload, EMqttQoS QoS, bool bRetain)
{
	if (auto* Client = GetClient(Name))
	{
		return Client->Publish(Topic, Payload, QoS, bRetain);
	}
	return 0;
}

int32 UMqttSubsystem::Subscribe(const FString& Name, const FString& Topic, EMqttQoS QoS)
{
	if (auto* Client = GetClient(Name))
	{
		return Client->Subscribe(Topic, QoS);
	}
	return 0;
}

int32 UMqttSubsystem::Unsubscribe(const FString& Name, const FString& Topic)
{
	if (auto* Client = GetClient(Name))
	{
		return Client->Unsubscribe(Topic);
	}
	return 0;
}

// ============================================================================
// Tick / C++ Access
// ============================================================================

void UMqttSubsystem::Tick(float DeltaTime)
{
	// Pump messages for all clients
	for (auto& Pair : Clients)
	{
		if (Pair.Value)
		{
			// Each client pumps independently — actual delegate dispatch
			// is handled by UMqttComponent. For raw subsystem clients,
			// message consumption would need to register callbacks.
			// We pump to keep the reconnect logic running.
			Pair.Value->PumpMessages(
				nullptr,  // raw subsystem clients don't consume messages here — use UMqttComponent
				nullptr,
				nullptr,
				nullptr
			);
		}
	}
}

FMqttClient* UMqttSubsystem::GetClient(const FString& Name) const
{
	if (auto* Found = Clients.Find(Name))
	{
		return Found->Get();
	}
	return nullptr;
}
