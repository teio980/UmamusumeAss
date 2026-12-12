using System.Runtime.InteropServices;

namespace Umamusume.UpdateCore;

public static class UpdatePlatform
{
    public const string Windows = "windows-x64";
    public const string MacOS = "osx-arm64";

    /// <summary>The platform whose full package is published, or null when releases have no package for this machine.</summary>
    public static string? Current =>
        OperatingSystem.IsWindows() && RuntimeInformation.OSArchitecture == Architecture.X64 ? Windows
        : OperatingSystem.IsMacOS() && RuntimeInformation.OSArchitecture == Architecture.Arm64 ? MacOS
        : null;

    public static string GetPackageName(string platform, string version) => platform switch
    {
        Windows => $"UmamusumeAss-v{version}-win-x64-full.zip",
        MacOS => $"UmamusumeAss-v{version}-osx-arm64.app.zip",
        _ => throw new PlatformNotSupportedException($"Unsupported platform: {platform}"),
    };
}
