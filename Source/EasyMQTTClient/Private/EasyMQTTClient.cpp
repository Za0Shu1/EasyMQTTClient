// Copyright Za0Shu1. All Rights Reserved.

#include "EasyMQTTClient.h"

#include "Interfaces/IPluginManager.h"
#include "HAL/PlatformProcess.h"

THIRD_PARTY_INCLUDES_START
#include "mosquitto.h"
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "FEasyMQTTClientModule"

DEFINE_LOG_CATEGORY(LogEasyMqttClient);

void FEasyMQTTClientModule::StartupModule()
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("============================================"));
	UE_LOG(LogEasyMqttClient, Log, TEXT("EasyMQTTClient module starting up..."));

	// Explicitly push the plugin's Binaries directory so Windows can find mosquitto.dll
	const FString PluginDir = IPluginManager::Get().FindPlugin(TEXT("EasyMQTTClient"))->GetBaseDir();
	const FString DLLPath = PluginDir / TEXT("Binaries/Win64/");

	UE_LOG(LogEasyMqttClient, Log, TEXT("  Plugin dir: %s"), *PluginDir);
	UE_LOG(LogEasyMqttClient, Log, TEXT("  DLL search path: %s"), *DLLPath);

	FPlatformProcess::PushDllDirectory(*DLLPath);

	// Explicitly load mosquitto.dll before calling any mosquitto API
	MosquittoDllHandle = FPlatformProcess::GetDllHandle(*(DLLPath + "mosquitto.dll"));
	if (!MosquittoDllHandle)
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("  ❌ Failed to load mosquitto.dll from %s"), *DLLPath);
		UE_LOG(LogEasyMqttClient, Error, TEXT("  Make sure mosquitto.dll exists in Plugins/EasyMQTTClient/Binaries/Win64/"));
		FPlatformProcess::PopDllDirectory(*DLLPath);
		return;
	}
	UE_LOG(LogEasyMqttClient, Log, TEXT("  ✅ mosquitto.dll loaded"));

	FPlatformProcess::PopDllDirectory(*DLLPath);

	// One-time libmosquitto initialization (must be called before any other mosquitto API)
	int Result = mosquitto_lib_init();
	if (Result == MOSQ_ERR_SUCCESS)
	{
		int32 Major, Minor, Revision;
		mosquitto_lib_version(&Major, &Minor, &Revision);
		UE_LOG(LogEasyMqttClient, Log, TEXT("  ✅ libmosquitto initialized (v%d.%d.%d)"), Major, Minor, Revision);
	}
	else
	{
		UE_LOG(LogEasyMqttClient, Error, TEXT("  ❌ mosquitto_lib_init() failed: error code %d"), Result);
	}

	UE_LOG(LogEasyMqttClient, Log, TEXT("EasyMQTTClient module startup complete"));
	UE_LOG(LogEasyMqttClient, Log, TEXT("============================================"));
}

void FEasyMQTTClientModule::ShutdownModule()
{
	UE_LOG(LogEasyMqttClient, Log, TEXT("EasyMQTTClient module shutting down..."));
	mosquitto_lib_cleanup();
	UE_LOG(LogEasyMqttClient, Log, TEXT("  libmosquitto cleaned up"));

	if (MosquittoDllHandle)
	{
		FPlatformProcess::FreeDllHandle(MosquittoDllHandle);
		MosquittoDllHandle = nullptr;
	}
	UE_LOG(LogEasyMqttClient, Log, TEXT("EasyMQTTClient module shutdown complete"));
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEasyMQTTClientModule, EasyMQTTClient)
