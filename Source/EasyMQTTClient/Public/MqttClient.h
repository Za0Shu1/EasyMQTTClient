// Copyright Za0Shu1. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MqttTypes.h"
#include "HAL/CriticalSection.h"

// Forward-declare mosquitto handle
struct mosquitto;
struct mosquitto_message;

/**
 * Internal event produced by mosquitto callbacks (worker thread) and
 * consumed by PumpMessages (GameThread). Plain-old-data, trivially copyable.
 */
struct FMqttInternalEvent
{
	enum class EType : uint8
	{
		None,
		Connected,
		Disconnected,
		ConnectionFailed,
		Error,
	};

	EType Type = EType::None;
	int32 ReasonCode = 0;
	FString ErrorMessage;
};

/**
 * Raw C++ MQTT client wrapping libmosquitto.
 *
 * - Owned by a UMqttComponent (which receives game-thread callbacks).
 * - Uses a manual FRunnableThread running mosquitto_loop() instead of
 *   mosquitto_loop_start(), because some mosquitto DLL builds lack
 *   internal thread support (MOSQ_ERR_NOT_SUPPORTED on Windows).
 * - All mosquitto callbacks arrive on the network thread and are dispatched
 *   to the GameThread via TQueue + game-thread polling (Tick).
 * - ** CRITICAL **: mosquitto_subscribe / mosquitto_unsubscribe MUST be called
 *   from the NetworkThread only. Calling them from GameThread while
 *   mosquitto_loop runs on NetworkThread causes socket errors on Windows.
 *   Subscribe() only records the subscription; actual SUBSCRIBE packets are
 *   sent by the NetworkThread via ReplaySubscriptions().
 *
 * Thread safety: public API is safe to call from any thread.
 * PumpMessages MUST be called from GameThread only.
 */
class EASYMQTTCLIENT_API FMqttClient
{
public:
	FMqttClient();
	~FMqttClient();

	// ---- Lifecycle ----

	/** Initialize the client with a config. Must call before Connect. */
	bool Initialize(const FMqttConnectionConfig& InConfig);

	/** Connect to the broker. Non-blocking — result comes via delegate.
	 *  @param bResetBackoff If true, reset the auto-reconnect backoff counter. */
	void Connect(bool bResetBackoff = true);

	/** Disconnect gracefully. */
	void Disconnect();

	/** Returns true if currently connected. */
	bool IsConnected() const;

	/** Seed auto-subscribe topics (called once before Connect). */
	void SeedAutoSubscriptions(const TMap<FString, EMqttQoS>& Topics);

	/** Get current connection state. */
	EMqttConnectionState GetConnectionState() const;

	// ---- Publish / Subscribe ----

	/** Publish a UTF-8 string payload. Returns mid (>0) on success, 0 on failure. */
	int32 Publish(const FString& Topic, const FString& Payload, EMqttQoS QoS, bool bRetain);

	/** Publish raw bytes. Returns mid (>0) on success, 0 on failure. */
	int32 PublishBytes(const FString& Topic, const TArray<uint8>& Payload, EMqttQoS QoS, bool bRetain);

	/**
	 * Subscribe to a topic.
	 * - If called before connect: just records the subscription; sent on connect.
	 * - If called after connect: records + signals NetworkThread to send ASAP.
	 * Returns mid (>0) on success, 0 on failure.
	 */
	int32 Subscribe(const FString& Topic, EMqttQoS QoS);

	/**
	 * Unsubscribe from a topic.
	 * Same async model as Subscribe — actual UNSUBSCRIBE sent by NetworkThread.
	 */
	int32 Unsubscribe(const FString& Topic);

	// ---- Message Pump (call each frame on GameThread) ----

	/** Process queued messages on the game thread. Called from Tick. */
	void PumpMessages(TFunction<void(const FMqttMessage&)> OnMessage,
					  TFunction<void()> OnConnected,
					  TFunction<void(int32)> OnDisconnected,
					  TFunction<void(const FString&)> OnError);

private:
	// ---- Static C callbacks for libmosquitto ----
	static void OnMosquittoConnect(struct mosquitto* Mosq, void* UserData, int Result);
	static void OnMosquittoDisconnect(struct mosquitto* Mosq, void* UserData, int Reason);
	static void OnMosquittoMessage(struct mosquitto* Mosq, void* UserData, const struct mosquitto_message* Msg);
	static void OnMosquittoPublish(struct mosquitto* Mosq, void* UserData, int Mid);
	static void OnMosquittoSubscribe(struct mosquitto* Mosq, void* UserData, int Mid, int QoSCount, const int* GrantedQoS);
	static void OnMosquittoLog(struct mosquitto* Mosq, void* UserData, int Level, const char* Str);

	// ---- Internal helpers ----
	void SetWill(const FMqttConnectionConfig& Config);
	void EnqueueEvent(FMqttInternalEvent Event);
	void EnqueueMessage(const FMqttMessage& Message);

	/**
	 * Send all tracked subscriptions to the broker.
	 * MUST be called from NetworkThread only (inside mosquitto_loop callback
	 * or between mosquitto_loop iterations).
	 */
	void ReplaySubscriptions();

	// ---- Network thread ----
	bool StartNetworkThread();
	void StopNetworkThread();

	// NetworkThread::Run() needs access to CheckPendingOperations
	friend class FMqttNetworkThread;

	/** Called by NetworkThread to process GameThread-queued publishes & subscriptions. */
	void CheckPendingOperations();

	// ---- Data ----
	struct mosquitto* Mosq = nullptr;
	FMqttConnectionConfig Config;
	TAtomic<EMqttConnectionState> ConnectionState{EMqttConnectionState::Disconnected};

	// Message queue (thread-safe MPSC)
	TQueue<FMqttMessage> IncomingMessages;

	// Event queue (thread-safe MPSC)
	TQueue<FMqttInternalEvent> EventQueue;

	// Network thread
	class FMqttNetworkThread* NetworkThread = nullptr;
	TAtomic<bool> bNetworkThreadRunning{false};

	// Auto-reconnect
	TAtomic<bool> bShouldReconnect{false};
	int32 ReconnectAttempt = 0;
	double NextReconnectTime = 0.0;
	double ConnectionEstablishedTime = 0.0;

	// ---- Subscription tracking ----
	// GameThread writes (Subscribe/Unsubscribe), NetworkThread reads (ReplaySubscriptions)
	mutable FCriticalSection SubscriptionsLock;
	TMap<FString, EMqttQoS> Subscriptions;

	// ---- Pending publish queue (GameThread → NetworkThread) ----
	// Publish/PublishBytes enqueue here; NetworkThread drains via CheckPendingOperations.
	// This avoids calling mosquitto_publish from GameThread (same socket conflict as Subscribe).
	struct FPendingPublish
	{
		FString Topic;
		TArray<uint8> Payload;
		EMqttQoS QoS = EMqttQoS::QoS0;
		bool bRetain = false;
	};
	TQueue<FPendingPublish, EQueueMode::Mpsc> PendingPublishes;

	// Atomic flag: GameThread sets true when subscriptions change (Subscribe/Unsubscribe).
	// Publish uses a separate queue (PendingPublishes) and does NOT set this flag.
	TAtomic<bool> bHasPendingSubscriptions{false};

	// Set by OnMosquittoConnect callback; causes CheckPendingOperations to replay
	// subscriptions on the NEXT mosquitto_loop iteration (not inside the callback).
	TAtomic<bool> bConnectJustHappened{false};

	bool bAutoSubscriptionsSeeded = false;
};
