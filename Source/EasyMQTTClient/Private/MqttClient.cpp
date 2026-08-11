// Copyright Za0Shu1. All Rights Reserved.

#include "MqttClient.h"
#include "EasyMQTTClient.h"

#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/PlatformProcess.h"

THIRD_PARTY_INCLUDES_START
#include "mosquitto.h"
THIRD_PARTY_INCLUDES_END

// ============================================================================
// Internal network thread — runs mosquitto_loop() in a blocking manner.
// This replaces mosquitto_loop_start() which fails with MOSQ_ERR_NOT_SUPPORTED
// on some Windows mosquitto DLL builds.
// ============================================================================

class FMqttClient;  // forward-declare

class FMqttNetworkThread : public FRunnable
{
public:
	FMqttNetworkThread(struct mosquitto* InMosq, TAtomic<bool>& InRunningFlag, FMqttClient* InOwner)
		: Mosq(InMosq)
		, bRunning(InRunningFlag)
		, Owner(InOwner)
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] NetworkThread created"));
	}

	virtual ~FMqttNetworkThread() override = default;

	virtual uint32 Run() override
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ▶ Network thread started (ID=%d)"),
			FPlatformTLS::GetCurrentThreadId());

		while (bRunning)
		{
			// mosquitto_loop blocks up to 100ms, processes network I/O + callbacks
			int Result = mosquitto_loop(Mosq, 100, 1);

			// After each loop iteration, process GameThread-queued publishes & subscriptions
			if (Owner)
			{
				Owner->CheckPendingOperations();
			}

			if (Result == MOSQ_ERR_NO_CONN)
			{
				// No connection — wait a bit before retrying.
				// This happens during reconnection backoff.
				FPlatformProcess::Sleep(0.1f);
			}
			else if (Result == MOSQ_ERR_INVAL)
			{
				UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] mosquitto_loop returned MOSQ_ERR_INVAL — stopping network thread"));
				break;
			}
			else if (Result != MOSQ_ERR_SUCCESS && Result != MOSQ_ERR_CONN_LOST)
			{
				UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient] mosquitto_loop returned unexpected error %d"), Result);
			}
		}

		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ■ Network thread stopped"));
		return 0;
	}

	virtual void Stop() override
	{
		bRunning = false;
	}

	virtual void Exit() override
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] NetworkThread Exit() called"));
	}

private:
	struct mosquitto* Mosq;
	TAtomic<bool>& bRunning;
	FMqttClient* Owner;
};


// ============================================================================
// Construction / Destruction
// ============================================================================

FMqttClient::FMqttClient()
{
	UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] Constructor"));
}

FMqttClient::~FMqttClient()
{
	UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] Destructor — disconnecting..."));
	Disconnect();

	if (Mosq)
	{
		mosquitto_destroy(Mosq);
		Mosq = nullptr;
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] mosquitto instance destroyed"));
	}
}

// ============================================================================
// Initialize
// ============================================================================

bool FMqttClient::Initialize(const FMqttConnectionConfig& InConfig)
{
	Config = InConfig;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ===== Initialize ====="));
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Host: %s"), *Config.Host);
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Port: %d"), Config.Port);
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   KeepAlive: %ds"), Config.KeepAliveSeconds);
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   CleanSession: %s"), Config.bCleanSession ? TEXT("true") : TEXT("false"));
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   AutoReconnect: %s"), Config.bAutoReconnect ? TEXT("true") : TEXT("false"));

	// Generate a random client ID if none provided
	if (Config.ClientId.IsEmpty())
	{
		Config.ClientId = FString::Printf(TEXT("UE5-EasyMQTT-%08x"), FMath::Rand());
	}
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   ClientId: %s"), *Config.ClientId);

	// Create mosquitto instance
	Mosq = mosquitto_new(
		TCHAR_TO_UTF8(*Config.ClientId),
		Config.bCleanSession,
		nullptr  // userdata field; we set it below via mosquitto_user_data_set
	);

	if (!Mosq)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] ❌ mosquitto_new failed — check libmosquitto initialization"));
		return false;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ✅ mosquitto_new succeeded"));

	// Set userdata pointer so callbacks can find this FMqttClient instance
	mosquitto_user_data_set(Mosq, this);

	// Register C callbacks
	mosquitto_connect_callback_set(Mosq, &FMqttClient::OnMosquittoConnect);
	mosquitto_disconnect_callback_set(Mosq, &FMqttClient::OnMosquittoDisconnect);
	mosquitto_message_callback_set(Mosq, &FMqttClient::OnMosquittoMessage);
	mosquitto_publish_callback_set(Mosq, &FMqttClient::OnMosquittoPublish);
	mosquitto_subscribe_callback_set(Mosq, &FMqttClient::OnMosquittoSubscribe);
	mosquitto_log_callback_set(Mosq, &FMqttClient::OnMosquittoLog);
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Callbacks registered"));

	// Set username/password if provided
	if (!Config.Username.IsEmpty())
	{
		mosquitto_username_pw_set(
			Mosq,
			TCHAR_TO_UTF8(*Config.Username),
			Config.Password.IsEmpty() ? nullptr : TCHAR_TO_UTF8(*Config.Password)
		);
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Auth: username set"));
	}
	else
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Auth: anonymous (no username)"));
	}

	// Set Last Will Testament
	SetWill(Config);

	// Auto-reconnect
	bShouldReconnect = Config.bAutoReconnect;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ===== Initialize OK ====="));
	return true;
}

// ============================================================================
// Connect / Disconnect
// ============================================================================

void FMqttClient::Connect(bool bResetBackoff)
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ---- Connect called (resetBackoff=%d) ----"), bResetBackoff);

	if (!Mosq)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] ❌ Connect: Client not initialized — call Initialize first"));

		FMqttInternalEvent Evt;
		Evt.Type = FMqttInternalEvent::EType::ConnectionFailed;
		Evt.ErrorMessage = TEXT("Client not initialized — call Initialize first");
		EventQueue.Enqueue(Evt);
		return;
	}

	ConnectionState = EMqttConnectionState::Connecting;

	// Only reset backoff on user-initiated connects, not auto-reconnect
	if (bResetBackoff)
	{
		ReconnectAttempt = 0;
		NextReconnectTime = 0.0;
	}

	// CRITICAL: Stop old network thread BEFORE calling mosquitto_connect.
	// mosquitto_loop on the old thread would conflict with mosquitto_connect
	// (same threading issue as Subscribe/Publish — socket conflict on Windows).
	StopNetworkThread();

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Connecting to %s:%d (keepalive=%d)..."),
		*Config.Host, Config.Port, Config.KeepAliveSeconds);

	int Result = mosquitto_connect(
		Mosq,
		TCHAR_TO_UTF8(*Config.Host),
		Config.Port,
		Config.KeepAliveSeconds
	);

	if (Result != MOSQ_ERR_SUCCESS)
	{
		FString ErrMsg;
		switch (Result)
		{
		case MOSQ_ERR_INVAL:    ErrMsg = TEXT("Invalid parameters — check host/port/keepalive"); break;
		case MOSQ_ERR_ERRNO:    ErrMsg = TEXT("System error — broker unreachable?"); break;
		case MOSQ_ERR_UNKNOWN:  ErrMsg = TEXT("Unknown error"); break;
		default:                ErrMsg = FString::Printf(TEXT("mosquitto_connect returned %d"), Result); break;
		}
		UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient] ❌ mosquitto_connect failed: %s (code %d)"), *ErrMsg, Result);

		// Use Disconnected (not Error) so auto-reconnect can retry
		ConnectionState = EMqttConnectionState::Disconnected;

		FMqttInternalEvent Evt;
		Evt.Type = FMqttInternalEvent::EType::ConnectionFailed;
		Evt.ErrorMessage = ErrMsg;
		EventQueue.Enqueue(Evt);
		return;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ✅ mosquitto_connect OK — TCP socket created"));

	// Start our manual network thread instead of mosquitto_loop_start()
	// (mosquitto_loop_start fails with MOSQ_ERR_NOT_SUPPORTED on some Windows builds)
	if (!StartNetworkThread())
	{
		// Use Disconnected (not Error) so auto-reconnect can retry
		ConnectionState = EMqttConnectionState::Disconnected;

		FMqttInternalEvent Evt;
		Evt.Type = FMqttInternalEvent::EType::ConnectionFailed;
		Evt.ErrorMessage = TEXT("Failed to start network thread");
		EventQueue.Enqueue(Evt);
		return;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ---- Connect: waiting for CONNACK callback ----"));
}

void FMqttClient::Disconnect()
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ---- Disconnect called ----"));
	bShouldReconnect = false;

	StopNetworkThread();

	if (Mosq)
	{
		mosquitto_disconnect(Mosq);
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   mosquitto_disconnect called"));
	}

	ConnectionState = EMqttConnectionState::Disconnected;
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ---- Disconnect complete ----"));
}

bool FMqttClient::IsConnected() const
{
	return ConnectionState == EMqttConnectionState::Connected;
}

EMqttConnectionState FMqttClient::GetConnectionState() const
{
	return ConnectionState;
}

// ============================================================================
// Network Thread Management
// ============================================================================

bool FMqttClient::StartNetworkThread()
{
	if (!Mosq)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] ❌ StartNetworkThread: Mosq is null"));
		return false;
	}

	if (NetworkThread)
	{
		UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient] StartNetworkThread: stale thread pointer — cleaning up"));
		delete NetworkThread;
		NetworkThread = nullptr;
	}

	bNetworkThreadRunning = true;
	NetworkThread = new FMqttNetworkThread(Mosq, bNetworkThreadRunning, this);

	// Create and start the FRunnableThread
	// "EasyMqttNet" is the thread name visible in debugger
	FRunnableThread* Thread = FRunnableThread::Create(
		NetworkThread,
		TEXT("EasyMqttNet"),
		0,                          // stack size (0 = default)
		TPri_Normal                 // priority
	);

	if (!Thread)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] ❌ FRunnableThread::Create failed!"));
		bNetworkThreadRunning = false;
		delete NetworkThread;
		NetworkThread = nullptr;
		return false;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ✅ Network thread created and started (FRunnableThread)"));
	return true;
}

void FMqttClient::StopNetworkThread()
{
	if (!NetworkThread)
	{
		return;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] Stopping network thread..."));

	bNetworkThreadRunning = false;
	NetworkThread->Stop();

	// Wait up to 2 seconds for the thread to finish cleanly
	// mosquitto_loop() with 100ms timeout should exit within ~100ms
	FPlatformProcess::Sleep(0.3f);

	delete NetworkThread;
	NetworkThread = nullptr;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Network thread destroyed"));
}

// ============================================================================
// Publish / Subscribe
// ============================================================================

int32 FMqttClient::Publish(const FString& Topic, const FString& Payload, EMqttQoS QoS, bool bRetain)
{
	FTCHARToUTF8 Utf8Payload(*Payload);
	return PublishBytes(
		Topic,
		TArray<uint8>((const uint8*)Utf8Payload.Get(), Utf8Payload.Length()),
		QoS,
		bRetain
	);
}

int32 FMqttClient::PublishBytes(const FString& Topic, const TArray<uint8>& Payload, EMqttQoS QoS, bool bRetain)
{
	if (!Mosq) return 0;

	// CRITICAL: Do NOT call mosquitto_publish from GameThread!
	// Same socket conflict as Subscribe — causes WinError 10053/10054.
	// Enqueue for NetworkThread to send via CheckPendingOperations.
	FPendingPublish Pending;
	Pending.Topic = Topic;
	Pending.Payload = Payload;
	Pending.QoS = QoS;
	Pending.bRetain = bRetain;
	PendingPublishes.Enqueue(MoveTemp(Pending));
	// Note: we intentionally do NOT set bHasPendingSubscriptions here —
	// only the PendingPublishes queue is drained in CheckPendingOperations.

	UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] 📤 Publish queued: '%s' (%d bytes, QoS=%d, retain=%d)"),
		*Topic, Payload.Num(), static_cast<int>(QoS), bRetain);

	return 1;  // async — actual publish happens on NetworkThread
}

int32 FMqttClient::Subscribe(const FString& Topic, EMqttQoS QoS)
{
	if (!Mosq) return 0;

	// CRITICAL: Do NOT call mosquitto_subscribe from GameThread!
	// mosquitto_loop runs on NetworkThread and concurrent socket access
	// on Windows causes WinError 10053/10054 (connection aborted).
	// Instead, record the subscription and signal the NetworkThread to send it.
	{
		FScopeLock Lock(&SubscriptionsLock);
		// Skip if already tracked with same QoS — prevents infinite
		// ReplaySubscriptions loop when Blueprint calls Subscribe repeatedly
		if (const EMqttQoS* Existing = Subscriptions.Find(Topic))
		{
			if (*Existing == QoS)
			{
				UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] 📥 Subscribe skipped (already tracked): '%s' (QoS=%d)"),
					*Topic, static_cast<int>(QoS));
				return 1;
			}
		}
		Subscriptions.Add(Topic, QoS);
	}
	bHasPendingSubscriptions = true;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 📥 Subscribe queued: '%s' (QoS=%d) [tracked: %d total]"),
		*Topic, static_cast<int>(QoS), Subscriptions.Num());

	return 1;  // async — actual subscribe happens on NetworkThread
}

int32 FMqttClient::Unsubscribe(const FString& Topic)
{
	if (!Mosq) return 0;

	// Remove from tracked subscriptions so it won't be replayed on reconnect
	{
		FScopeLock Lock(&SubscriptionsLock);
		Subscriptions.Remove(Topic);
	}
	bHasPendingSubscriptions = true;
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 📴 Unsubscribe queued: '%s' [tracked: %d total]"),
		*Topic, Subscriptions.Num());

	return 1;  // async — actual unsubscribe happens on NetworkThread
}

// ============================================================================
// Subscription Replay (called on every successful connect/reconnect)
// ============================================================================

void FMqttClient::ReplaySubscriptions()
{
	if (!Mosq)
	{
		UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient] ReplaySubscriptions: Mosq is null — skipping"));
		return;
	}

	// Snapshot subscriptions under lock (GameThread may be adding/removing concurrently)
	TArray<TPair<FString, EMqttQoS>> Snapshot;
	{
		FScopeLock Lock(&SubscriptionsLock);
		Snapshot.Reserve(Subscriptions.Num());
		for (const auto& Pair : Subscriptions)
		{
			Snapshot.Add(TPair<FString, EMqttQoS>(Pair.Key, Pair.Value));
		}
	}

	const int32 Count = Snapshot.Num();
	if (Count == 0)
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] ReplaySubscriptions: no subscriptions to replay"));
		return;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 🔄 Sending %d subscription(s) from NetworkThread..."), Count);
	for (const auto& Pair : Snapshot)
	{
		int Mid = 0;
		int Result = mosquitto_subscribe(Mosq, &Mid, TCHAR_TO_UTF8(*Pair.Key), static_cast<int>(Pair.Value));
		if (Result == MOSQ_ERR_SUCCESS)
		{
			UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   ✅ Subscribed: '%s' (QoS=%d, mid=%d)"),
				*Pair.Key, static_cast<int>(Pair.Value), Mid);
		}
		else
		{
			UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient]   ❌ Subscribe failed: '%s' (error=%d)"),
				*Pair.Key, Result);
		}
	}
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 🔄 Replay complete — %d subscription(s) sent"), Count);
}

void FMqttClient::CheckPendingOperations()
{
	// 1. Drain pending publishes (GameThread enqueued via Publish/PublishBytes)
	FPendingPublish PendingPub;
	while (PendingPublishes.Dequeue(PendingPub))
	{
		int Mid = 0;
		int Result = mosquitto_publish(
			Mosq,
			&Mid,
			TCHAR_TO_UTF8(*PendingPub.Topic),
			PendingPub.Payload.Num(),
			PendingPub.Payload.GetData(),
			static_cast<int>(PendingPub.QoS),
			PendingPub.bRetain
		);
		if (Result == MOSQ_ERR_SUCCESS)
		{
			UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] 📤 Publish sent from NetworkThread: '%s' (mid=%d)"),
				*PendingPub.Topic, Mid);
		}
		else
		{
			UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient] ❌ Publish failed from NetworkThread: '%s' (error=%d)"),
				*PendingPub.Topic, Result);
		}
	}

	// 2. Replay subscriptions if needed (post-connect or GameThread changes)
	if (bConnectJustHappened || bHasPendingSubscriptions)
	{
		bConnectJustHappened = false;
		bHasPendingSubscriptions = false;
		ReplaySubscriptions();
	}
}

void FMqttClient::SeedAutoSubscriptions(const TMap<FString, EMqttQoS>& Topics)
{
	if (bAutoSubscriptionsSeeded)
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] SeedAutoSubscriptions: already seeded (%d topics)"), Subscriptions.Num());
		return;
	}

	bAutoSubscriptionsSeeded = true;

	if (Topics.Num() == 0)
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] SeedAutoSubscriptions: no topics to seed"));
		return;
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 🌱 Seeding %d auto-subscribe topic(s)..."), Topics.Num());
	{
		FScopeLock Lock(&SubscriptionsLock);
		for (const auto& Pair : Topics)
		{
			Subscriptions.Add(Pair.Key, Pair.Value);
		}
	}
	for (const auto& Pair : Topics)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   🌱 Seeded: '%s' (QoS=%d)"), *Pair.Key, static_cast<int>(Pair.Value));
	}
}

// ============================================================================
// Message Pump (called each frame on GameThread)
// ============================================================================

void FMqttClient::PumpMessages(
	TFunction<void(const FMqttMessage&)> OnMessage,
	TFunction<void()> OnConnected,
	TFunction<void(int32)> OnDisconnected,
	TFunction<void(const FString&)> OnError)
{
	// Drain event queue
	FMqttInternalEvent Evt;
	while (EventQueue.Dequeue(Evt))
	{
		switch (Evt.Type)
		{
		case FMqttInternalEvent::EType::Connected:
			// Subscriptions are already replayed by OnMosquittoConnect on the NetworkThread.
			// Do NOT call mosquitto_subscribe here (GameThread) — it causes socket errors.
			UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 🟢 Pump: Connected — firing OnConnected delegate"));
			ConnectionState = EMqttConnectionState::Connected;
			// Track when this connection was established for stability detection
			ConnectionEstablishedTime = FPlatformTime::Seconds();
			if (OnConnected) OnConnected();
			break;

		case FMqttInternalEvent::EType::Disconnected:
		{
			UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 🔴 Pump: Disconnected (reason=%d) — firing OnDisconnected delegate"), Evt.ReasonCode);
			// If the connection was stable for > 5 seconds, reset the backoff
			// (genuine disconnect, not a flapping connection)
			double ConnectionDuration = FPlatformTime::Seconds() - ConnectionEstablishedTime;
			if (ConnectionDuration > 5.0 || ConnectionEstablishedTime == 0.0)
			{
				ReconnectAttempt = 0;
				NextReconnectTime = 0.0;
				UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient]   Connection was stable (%.1fs) — backoff reset"), ConnectionDuration);
			}
			else
			{
				UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient]   Connection lasted only %.1fs — keeping backoff (attempt %d)"), ConnectionDuration, ReconnectAttempt);
			}
			ConnectionState = EMqttConnectionState::Disconnected;
			if (OnDisconnected) OnDisconnected(Evt.ReasonCode);
			break;
		}

		case FMqttInternalEvent::EType::ConnectionFailed:
			UE_LOG(LogEasyMqttClient, Warning, TEXT("[MqttClient] ❌ Pump: ConnectionFailed — '%s'"), *Evt.ErrorMessage);
			// Use Disconnected (not Error) so auto-reconnect can keep retrying
			ConnectionState = EMqttConnectionState::Disconnected;
			if (OnError) OnError(Evt.ErrorMessage);
			break;

		case FMqttInternalEvent::EType::Error:
			UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] ❌ Pump: Error — '%s'"), *Evt.ErrorMessage);
			if (OnError) OnError(Evt.ErrorMessage);
			break;

		default:
			break;
		}
	}

	// Drain incoming messages
	FMqttMessage Msg;
	while (IncomingMessages.Dequeue(Msg))
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] 📨 Pump: Message on '%s': %s"),
			*Msg.Topic, *Msg.Payload.Left(128));
		if (OnMessage) OnMessage(Msg);
	}

	// Auto-reconnect logic (runs on GameThread)
	if (bShouldReconnect && ConnectionState == EMqttConnectionState::Disconnected)
	{
		double Now = FPlatformTime::Seconds();
		if (Now >= NextReconnectTime)
		{
			ReconnectAttempt++;
			int32 DelaySeconds = FMath::Min(
				(int32)(Config.InitialReconnectDelaySeconds * FMath::Pow(2.0f, ReconnectAttempt - 1)),
				Config.MaxReconnectDelaySeconds
			);
			NextReconnectTime = Now + DelaySeconds;

			UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] 🔄 Auto-reconnect attempt %d (next backoff=%ds)..."),
				ReconnectAttempt, DelaySeconds);
			// Don't reset backoff — Connect(false) preserves the attempt counter
			Connect(false);
		}
	}
}

// ============================================================================
// Internal Helpers
// ============================================================================

void FMqttClient::SetWill(const FMqttConnectionConfig& InConfig)
{
	if (InConfig.WillTopic.IsEmpty()) return;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient]   Will configured: '%s' -> '%s'"),
		*InConfig.WillTopic, *InConfig.WillPayload.Left(64));

	FTCHARToUTF8 WillTopicUTF8(*InConfig.WillTopic);
	FTCHARToUTF8 WillPayloadUTF8(*InConfig.WillPayload);

	mosquitto_will_set(
		Mosq,
		WillTopicUTF8.Get(),
		WillPayloadUTF8.Length(),
		WillPayloadUTF8.Get(),
		static_cast<int>(InConfig.WillQoS),
		InConfig.bWillRetain
	);
}

void FMqttClient::EnqueueEvent(FMqttInternalEvent Event)
{
	EventQueue.Enqueue(Event);
}

void FMqttClient::EnqueueMessage(const FMqttMessage& Message)
{
	IncomingMessages.Enqueue(Message);
}

// ============================================================================
// Static C Callbacks (called from mosquitto worker thread via mosquitto_loop)
// ============================================================================

void FMqttClient::OnMosquittoConnect(struct mosquitto* /*Mosq*/, void* UserData, int Result)
{
	FMqttClient* Self = static_cast<FMqttClient*>(UserData);
	if (!Self) return;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ↑ OnConnect callback (thread=%d, result=%d)"),
		FPlatformTLS::GetCurrentThreadId(), Result);

	if (Result == MOSQ_ERR_SUCCESS)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ✅ Broker connection accepted! (CONNACK received)"));

		// Defer ReplaySubscriptions to CheckPendingOperations (runs AFTER
		// mosquitto_loop returns, not inside the callback). Calling
		// mosquitto_subscribe from within the connect callback may cause
		// internal state issues in some libmosquitto builds.
		Self->bConnectJustHappened = true;

		FMqttInternalEvent Evt;
		Evt.Type = FMqttInternalEvent::EType::Connected;
		Self->EventQueue.Enqueue(Evt);
	}
	else
	{
		FString ErrMsg;
		switch (Result)
		{
		case MOSQ_ERR_PROTOCOL:     ErrMsg = TEXT("Protocol error — MQTT version mismatch between client and broker?"); break;
		case MOSQ_ERR_INVAL:        ErrMsg = TEXT("Invalid parameters"); break;
		case MOSQ_ERR_NOT_SUPPORTED: ErrMsg = TEXT("Feature not supported by broker"); break;
		case MOSQ_ERR_ERRNO:        ErrMsg = TEXT("Network error — broker unreachable or connection refused"); break;
		case MOSQ_ERR_AUTH:         ErrMsg = TEXT("Authentication failed — check username/password"); break;
		case MOSQ_ERR_ACL_DENIED:   ErrMsg = TEXT("ACL denied — insufficient permissions"); break;
		case 5:                     ErrMsg = TEXT("Connection refused — is the broker running on that port?"); break;  // MOSQ_ERR_CONN_REFUSED
		default:                    ErrMsg = FString::Printf(TEXT("Connection refused (code %d)"), Result); break;
		}

		UE_LOG(LogEasyMqttClient, Error, TEXT("[MqttClient] ❌ OnConnect FAILED: %s (code %d)"), *ErrMsg, Result);

		FMqttInternalEvent Evt;
		Evt.Type = FMqttInternalEvent::EType::ConnectionFailed;
		Evt.ErrorMessage = ErrMsg;
		Self->EventQueue.Enqueue(Evt);
	}
}

void FMqttClient::OnMosquittoDisconnect(struct mosquitto* /*Mosq*/, void* UserData, int Reason)
{
	FMqttClient* Self = static_cast<FMqttClient*>(UserData);
	if (!Self) return;

	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ↑ OnDisconnect callback (reason=%d)"), Reason);

	FMqttInternalEvent Evt;
	Evt.Type = FMqttInternalEvent::EType::Disconnected;
	Evt.ReasonCode = Reason;
	Self->EventQueue.Enqueue(Evt);
}

void FMqttClient::OnMosquittoMessage(struct mosquitto* /*Mosq*/, void* UserData, const struct mosquitto_message* Msg)
{
	FMqttClient* Self = static_cast<FMqttClient*>(UserData);
	if (!Self || !Msg) return;

	FMqttMessage UEMsg;
	UEMsg.Topic = UTF8_TO_TCHAR(Msg->topic);
	UEMsg.QoS = static_cast<EMqttQoS>(Msg->qos);
	UEMsg.bRetained = Msg->retain;

	if (Msg->payload && Msg->payloadlen > 0)
	{
		// Store raw bytes
		UEMsg.PayloadBytes.Append(static_cast<const uint8*>(Msg->payload), Msg->payloadlen);
		// Store as UTF-8 string
		UEMsg.Payload = FString(UTF8_TO_TCHAR(static_cast<const char*>(Msg->payload)));
	}

	UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] ↑ OnMessage: '%s' = %s"),
		*UEMsg.Topic, *UEMsg.Payload.Left(128));
	Self->IncomingMessages.Enqueue(UEMsg);
}

void FMqttClient::OnMosquittoPublish(struct mosquitto* /*Mosq*/, void* UserData, int Mid)
{
	UE_LOG(LogEasyMqttClient, Verbose, TEXT("[MqttClient] ↑ OnPublish ack (mid=%d)"), Mid);
}

void FMqttClient::OnMosquittoSubscribe(struct mosquitto* /*Mosq*/, void* UserData, int Mid, int /*QoSCount*/, const int* GrantedQoS)
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("[MqttClient] ↑ OnSubscribe ack (mid=%d, granted_qos=%d)"),
		Mid, GrantedQoS ? GrantedQoS[0] : -1);
}

void FMqttClient::OnMosquittoLog(struct mosquitto* /*Mosq*/, void* UserData, int Level, const char* Str)
{
	if (!Str) return;

	// Forward libmosquitto internal logs to our UE log category
	if (Level <= MOSQ_LOG_ERR)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("[mosquitto] %s"), UTF8_TO_TCHAR(Str));
	}
	else if (Level <= MOSQ_LOG_WARNING)
	{
		UE_LOG(LogEasyMqttClient, Warning, TEXT("[mosquitto] %s"), UTF8_TO_TCHAR(Str));
	}
	else if (Level <= MOSQ_LOG_NOTICE)
	{
		UE_LOG(LogEasyMqttClient, Log, TEXT("[mosquitto] %s"), UTF8_TO_TCHAR(Str));
	}
	else
	{
		UE_LOG(LogEasyMqttClient, Verbose, TEXT("[mosquitto] %s"), UTF8_TO_TCHAR(Str));
	}
}
