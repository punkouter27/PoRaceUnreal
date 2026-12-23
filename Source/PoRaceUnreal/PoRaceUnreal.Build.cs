using System;
using System.Diagnostics;
using System.IO;
using UnrealBuildTool;

public class PoRaceUnreal : ModuleRules
{
	public PoRaceUnreal(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "URLab", "DeveloperSettings" });
		PrivateDependencyModuleNames.AddRange(new string[] { "NNE", "Json", "Slate", "SlateCore", "InputCore" });

		// One version stamp (Po Game Standard): UTC yyMMdd of the HEAD commit (the web build uses the same rule), else today (UTC).
		string Stamp = DateTime.UtcNow.ToString("yyMMdd");
		try
		{
			var Git = Process.Start(new ProcessStartInfo("git", "log -1 --format=%ct")
				{ WorkingDirectory = ModuleDirectory, RedirectStandardOutput = true, UseShellExecute = false, CreateNoWindow = true });
			string Out = Git.StandardOutput.ReadToEnd().Trim();
			Git.WaitForExit();
			long Secs;
			if (Git.ExitCode == 0 && long.TryParse(Out, out Secs)) Stamp = DateTimeOffset.FromUnixTimeSeconds(Secs).UtcDateTime.ToString("yyMMdd");
		}
		catch (Exception) {}
		PublicDefinitions.Add("PORACE_BUILD_VERSION=\"" + Stamp + "\"");
		// Runtime data the game reads via FPaths::ProjectDir() (RaceRegistry, RacerController) lives outside Content/,
		// which packaging never stages: on Android the menu came up with no tracks or racers. Stage it into the pak (UFS)
		// at the same project-relative path so the ProjectDir() reads work unchanged on every platform.
		string ProjectRoot = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", ".."));
		foreach (string Rel in new[]
		{
			"data/tracks",
			"data/characters",
			"data/models",
			"data/models/tracks",
			"data/models/brains",
			"unite/models/audience_worm3",
			"unite/brains/audience_worm3_crawl_patrol_v1"
		})
		{
			string Dir = Path.Combine(ProjectRoot, Rel);
			if (!Directory.Exists(Dir)) continue;
			foreach (string Ext in new[] { "*.json", "*.onnx", "*.xml" })
				if (Directory.GetFiles(Dir, Ext).Length > 0) RuntimeDependencies.Add("$(ProjectDir)/" + Rel + "/" + Ext, StagedFileType.UFS);
		}
		RuntimeDependencies.Add("$(ProjectDir)/data/reward_config.json", StagedFileType.UFS);
		RuntimeDependencies.Add("$(ProjectDir)/contracts.lock.json", StagedFileType.UFS);
	}
}
