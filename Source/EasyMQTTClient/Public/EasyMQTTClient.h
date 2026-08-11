// Copyright Za0Shu1. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

// Custom log category for the entire EasyMQTTClient plugin
DECLARE_LOG_CATEGORY_EXTERN(LogEasyMqttClient, Log, All);

/**
 * EasyMQTTClient Module
 *
 * Provides:
 *  - UMqttComponent  (ActorComponent — per-Actor MQTT client, Blueprint-friendly)
 *  - UMqttSubsystem  (GameInstanceSubsystem — global MQTT connection manager)
 *  - FMqttClient     (Raw C++ wrapper around libmosquitto, thread-safe)
 *
 * ThirdParty:
 *  - libmosquitto    (static import library + runtime DLL, from mosquitto.org)
 */
class FEasyMQTTClientModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void* MosquittoDllHandle = nullptr;
};
