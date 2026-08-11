// Copyright Za0Shu1. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class EasyMQTTClient : ModuleRules
{
	public EasyMQTTClient(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// ---- Public dependencies (exposed to consumers of this module) ----
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"Projects",       // Required for UGameInstanceSubsystem
		});

		// ---- Private dependencies (internal only) ----
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
		});

		// ---- ThirdParty: libmosquitto ----
		string ThirdPartyPath = Path.Combine(ModuleDirectory, "ThirdParty", "mosquitto");

		// Public include path (exposed so consumers can include mosquitto.h if needed)
		PublicIncludePaths.Add(Path.Combine(ThirdPartyPath, "include"));

		// Private include path for internal use
		PrivateIncludePaths.Add(Path.Combine(ThirdPartyPath, "include"));

		// Static import library
		string MosquittoLibPath = Path.Combine(ThirdPartyPath, "lib", "Win64");
		PublicAdditionalLibraries.Add(Path.Combine(MosquittoLibPath, "mosquitto.lib"));

		// Delay-load the DLL — we ship mosquitto.dll alongside the game binary
		PublicDelayLoadDLLs.Add("mosquitto.dll");

		// Copy mosquitto.dll to output directory
		RuntimeDependencies.Add(
			Path.Combine("$(BinaryOutputDir)", "mosquitto.dll"),
			Path.Combine(ThirdPartyPath, "bin", "Win64", "mosquitto.dll"),
			StagedFileType.NonUFS
		);

		// ---- Preprocessor defines ----
		// Define this so mosquitto.h uses dllimport
		PublicDefinitions.Add("LIBMOSQUITTO_EXPORTS");
	}
}
