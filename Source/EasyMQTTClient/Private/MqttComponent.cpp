// Copyright Za0Shu1. All Rights Reserved.

#include "MqttComponent.h"
#include "MqttClient.h"
#include "EasyMQTTClient.h"

UMqttComponent::UMqttComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.0f;  // tick every frame for message pump
}

UMqttComponent::~UMqttComponent()
{
}

void UMqttComponent::BeginPlay()
{
	Super::BeginPlay();

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] ===== BeginPlay on %s ====="), *GetOwner()->GetName());

	if (bAutoConnect)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent]   bAutoConnect=true — initializing and connecting automatically"));
		Initialize(ConnectionConfig);
		Connect();
	}
	else
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent]   bAutoConnect=false — waiting for manual Connect() call"));
	}

	if (AutoSubscribeTopics.Num() > 0)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent]   AutoSubscribe: %d topic(s) configured — will subscribe after connected"),
			AutoSubscribeTopics.Num());
		for (const auto& Pair : AutoSubscribeTopics)
		{
			UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent]     - '%s' (QoS %d)"), *Pair.Key, static_cast<int>(Pair.Value));
		}
	}
}

void UMqttComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Client)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] EndPlay — disconnecting MQTT client"));
		Client->Disconnect();
	}

	Super::EndPlay(EndPlayReason);
}

void UMqttComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (Client)
	{
		DoPumpMessages();
	}
}

// ============================================================================
// Blueprint API
// ============================================================================

void UMqttComponent::Initialize(const FMqttConnectionConfig& InConfig)
{
	ConnectionConfig = InConfig;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] Initialize: host=%s port=%d clientId=%s"),
		*ConnectionConfig.Host, ConnectionConfig.Port,
		ConnectionConfig.ClientId.IsEmpty() ? TEXT("(auto)") : *ConnectionConfig.ClientId);

	// mosquitto_lib_init() is called once in FEasyMQTTClientModule::StartupModule()

	Client = MakeUnique<FMqttClient>();
	bInitialized = Client->Initialize(ConnectionConfig);

	if (!bInitialized)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttComponent] ❌ Failed to initialize MQTT client"));
		Client.Reset();
	}
	else
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] ✅ MQTT client initialized successfully"));
	}
}

void UMqttComponent::Connect()
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] Connect() called"));

	if (!Client)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent]   Client not yet initialized — auto-initializing..."));
		// Auto-initialize with current config if not done yet
		Initialize(ConnectionConfig);
	}

	if (Client)
	{
		// Seed auto-subscribe topics BEFORE connecting so they are replayed on every connect/reconnect
		Client->SeedAutoSubscriptions(AutoSubscribeTopics);
		Client->Connect();
	}
}

void UMqttComponent::Disconnect()
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] Disconnect() called"));

	if (Client)
	{
		Client->Disconnect();
	}
}

bool UMqttComponent::IsConnected() const
{
	return Client && Client->IsConnected();
}

int32 UMqttComponent::Publish(const FString& Topic, const FString& Payload, EMqttQoS QoS, bool bRetain)
{
	if (!Client) return 0;
	return Client->Publish(Topic, Payload, QoS, bRetain);
}

int32 UMqttComponent::PublishBytes(const FString& Topic, const TArray<uint8>& Payload, EMqttQoS QoS, bool bRetain)
{
	if (!Client) return 0;
	return Client->PublishBytes(Topic, Payload, QoS, bRetain);
}

int32 UMqttComponent::Subscribe(const FString& Topic, EMqttQoS QoS)
{
	if (!Client) return 0;
	return Client->Subscribe(Topic, QoS);
}

int32 UMqttComponent::Unsubscribe(const FString& Topic)
{
	if (!Client) return 0;
	return Client->Unsubscribe(Topic);
}

// ============================================================================
// Message Pump — drain queues and fire Blueprint delegates (GameThread only)
// ============================================================================

void UMqttComponent::DoPumpMessages()
{
	if (!Client) return;

	// Local flags to capture events during PumpMessages call
	bool bGotConnected = false;
	bool bGotDisconnected = false;
	bool bGotError = false;
	int32 DisconnectReason = 0;
	FString ErrorMessage;
	TArray<FMqttMessage> Messages;

	Client->PumpMessages(
		[&Messages](const FMqttMessage& Msg) { Messages.Add(Msg); },
		[&bGotConnected]() { bGotConnected = true; },
		[&bGotDisconnected, &DisconnectReason](int32 Reason) { bGotDisconnected = true; DisconnectReason = Reason; },
		[&bGotError, &ErrorMessage](const FString& Err) { bGotError = true; ErrorMessage = Err; }
	);

	// Fire Blueprint delegates (this function runs on GameThread)

	if (bGotConnected)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] 🔔 Broadcasting OnConnected delegate"));
		// Note: AutoSubscribeTopics are seeded via FMqttClient::SeedAutoSubscriptions() in Connect()
		// and automatically replayed by FMqttClient::ReplaySubscriptions() on every connect/reconnect.
		// No need to Subscribe() here — FMqttClient handles it.
		OnConnected.Broadcast();
	}

	if (bGotDisconnected)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttComponent] 🔔 Broadcasting OnDisconnected delegate (reason=%d)"), DisconnectReason);
		OnDisconnected.Broadcast(DisconnectReason);
	}

	if (bGotError)
	{
		UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttComponent] 🔔 Broadcasting OnConnectionFailed delegate: '%s'"), *ErrorMessage);
		OnConnectionFailed.Broadcast(ErrorMessage);
		OnError.Broadcast(ErrorMessage);
	}

	for (const FMqttMessage& Msg : Messages)
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttComponent] 🔔 Broadcasting OnMessageReceived: '%s' = %s"),
			*Msg.Topic, *Msg.Payload.Left(128));
		OnMessageReceived.Broadcast(Msg);
	}
}
