using System;
using System.Diagnostics;
using System.IO;
using UnrealBuildTool;

public class PoRaceUnreal : ModuleRules
{
	public PoRaceUnreal(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "URLab", "DeveloperSettings", "AudioMixer", "SignalProcessing", "ProceduralMeshComponent" });
		PrivateDependencyModuleNames.AddRange(new string[] { "NNE", "Json", "JsonUtilities", "HTTP", "RenderCore", "RHI", "Slate", "SlateCore", "InputCore" });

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
		string[] StagedExts = new[] { "*.json", "*.onnx", "*.xml" };
		Action<string> StageDir = (string Rel) =>
		{
			string NormRel = Rel.Replace('\\', '/');
			string Dir = Path.Combine(ProjectRoot, NormRel);
			if (!Directory.Exists(Dir)) return;
			foreach (string Ext in StagedExts)
				if (Directory.GetFiles(Dir, Ext).Length > 0) RuntimeDependencies.Add("$(ProjectDir)/" + NormRel + "/" + Ext, StagedFileType.UFS);
		};
		foreach (string Rel in new[]
		{
			"data/tracks",
			"data/characters",
			"data/models",
			"data/models/tracks",
			"data/models/brains"
		}) StageDir(Rel);
		foreach (string RootRel in new[] { "unite/brains", "unite/models" })
		{
			string RootDir = Path.Combine(ProjectRoot, RootRel);
			if (!Directory.Exists(RootDir)) continue;
			StageDir(RootRel);
			foreach (string SubDir in Directory.GetDirectories(RootDir, "*", SearchOption.AllDirectories))
			{
				StageDir(Path.GetRelativePath(ProjectRoot, SubDir));
			}
		}
		RuntimeDependencies.Add("$(ProjectDir)/data/reward_config.json", StagedFileType.UFS);
		RuntimeDependencies.Add("$(ProjectDir)/contracts.lock.json", StagedFileType.UFS);
		if (File.Exists(Path.Combine(ProjectRoot, "agents/registry.json")))
			RuntimeDependencies.Add("$(ProjectDir)/agents/registry.json", StagedFileType.UFS);
	}
}
