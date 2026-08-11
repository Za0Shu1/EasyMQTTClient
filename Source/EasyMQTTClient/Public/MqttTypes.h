// Copyright Za0Shu1. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MqttTypes.generated.h"

// ============================================================================
// QoS Level
// ============================================================================

UENUM(BlueprintType)
enum class EMqttQoS : uint8
{
	/** Fire and forget — at most once delivery */
	QoS0 = 0 UMETA(DisplayName = "QoS 0 - At Most Once"),

	/** At least once delivery (may duplicate) */
	QoS1 = 1 UMETA(DisplayName = "QoS 1 - At Least Once"),

	/** Exactly once delivery */
	QoS2 = 2 UMETA(DisplayName = "QoS 2 - Exactly Once"),
};

// ============================================================================
// Connection State
// ============================================================================

UENUM(BlueprintType)
enum class EMqttConnectionState : uint8
{
	Disconnected,
	Connecting,
	Connected,
	Disconnecting,
	Error,
};

// ============================================================================
// Connection Settings (Blueprint-facing struct)
// ============================================================================

USTRUCT(BlueprintType)
struct EASYMQTTCLIENT_API FMqttConnectionConfig
{
	GENERATED_BODY()

	/** Broker hostname or IP, e.g. "127.0.0.1" */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Connection")
	FString Host = TEXT("127.0.0.1");

	/** Broker port, default 1883 (MQTT); 8883 for MQTTS */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Connection", meta = (ClampMin = "1", ClampMax = "65535"))
	int32 Port = 1883;

	/** Keep-alive interval in seconds. Broker disconnects if no packet in this window */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Connection", meta = (ClampMin = "5", ClampMax = "65535"))
	int32 KeepAliveSeconds = 60;

	/** Unique client ID. If empty, a random ID is generated */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Connection")
	FString ClientId;

	/** Username (can be empty for anonymous brokers) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Authentication")
	FString Username;

	/** Password (can be empty) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Authentication")
	FString Password;

	/** Use clean session — broker forgets subscriptions on disconnect if true */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Session")
	bool bCleanSession = true;

	/** Enable auto-reconnect on unexpected disconnect */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Reconnect")
	bool bAutoReconnect = true;

	/** Initial reconnect delay in seconds (doubles each attempt, capped at MaxReconnectDelay) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Reconnect", meta = (ClampMin = "1", ClampMax = "60"))
	int32 InitialReconnectDelaySeconds = 2;

	/** Maximum reconnect delay in seconds */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Reconnect", meta = (ClampMin = "5", ClampMax = "300"))
	int32 MaxReconnectDelaySeconds = 60;

	/** Last-Will Testament topic (leave empty to disable LWT) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Last Will")
	FString WillTopic;

	/** LWT payload as UTF-8 string */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Last Will")
	FString WillPayload;

	/** LWT QoS */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Last Will")
	EMqttQoS WillQoS = EMqttQoS::QoS0;

	/** LWT retain flag */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MQTT|Last Will")
	bool bWillRetain = false;
};

// ============================================================================
// Received Message (Blueprint-facing struct)
// ============================================================================

USTRUCT(BlueprintType)
struct EASYMQTTCLIENT_API FMqttMessage
{
	GENERATED_BODY()

	/** Topic this message was published to */
	UPROPERTY(BlueprintReadOnly, Category = "MQTT|Message")
	FString Topic;

	/** Payload as UTF-8 string */
	UPROPERTY(BlueprintReadOnly, Category = "MQTT|Message")
	FString Payload;

	/** Raw payload bytes */
	UPROPERTY(BlueprintReadOnly, Category = "MQTT|Message")
	TArray<uint8> PayloadBytes;

	/** QoS level this message was delivered with */
	UPROPERTY(BlueprintReadOnly, Category = "MQTT|Message")
	EMqttQoS QoS = EMqttQoS::QoS0;

	/** Whether this is a retained message */
	UPROPERTY(BlueprintReadOnly, Category = "MQTT|Message")
	bool bRetained = false;
};

// ============================================================================
// Delegates
// ============================================================================

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnMqttConnected);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMqttDisconnected, int32, ReasonCode);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMqttConnectionFailed, const FString&, ErrorMessage);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMqttMessageReceived, const FMqttMessage&, Message);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnMqttPublishCompleted, int32, MessageId, bool, bSuccess);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnMqttSubscribed, const FString&, Topic, EMqttQoS, GrantedQoS);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMqttError, const FString&, ErrorMessage);
