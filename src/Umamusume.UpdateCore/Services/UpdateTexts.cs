using System.Text.RegularExpressions;

namespace Umamusume.UpdateCore;

/// <summary>Words for the update UI, shared by both front ends.</summary>
/// <param name="isEnglish">Asked for every text, because the language can change while the application runs.</param>
public sealed partial class UpdateTexts(Func<bool> isEnglish)
{
    public string Pick(string chinese, string english) => isEnglish() ? english : chinese;

    public string Status(UpdateSession session) => session.Phase switch
    {
        UpdatePhase.Checking => Pick("正在检查更新…", "Checking for updates…"),
        UpdatePhase.UpToDate => Pick($"已是最新版本 {session.CurrentVersion}", $"Version {session.CurrentVersion} is up to date"),
        UpdatePhase.Available => Pick($"发现新版本 {session.Available!.Version}", $"Version {session.Available!.Version} is available"),
        UpdatePhase.Downloading => Pick($"正在下载新版本 {session.Available!.Version}", $"Downloading version {session.Available!.Version}"),
        UpdatePhase.Ready => Pick($"新版本 {session.Staged!.Version} 已下载，重启后生效", $"Version {session.Staged!.Version} is downloaded; restart to install it"),
        UpdatePhase.Installing => Pick($"正在安装新版本 {session.Staged!.Version}", $"Installing version {session.Staged!.Version}"),
        UpdatePhase.CleaningCache => Pick("正在清理更新缓存…", "Cleaning the update cache…"),
        _ => Pick($"当前版本 {session.CurrentVersion}", $"Version {session.CurrentVersion}"),
    } + (session.LastChecked is { } time && !session.IsBusy ? Pick($" · {time:HH:mm} 检查", $" · checked at {time:HH:mm}") : string.Empty);

    public static string OfferTitle(UpdateSession session) => session.Available is not { } release ? string.Empty
        : release.Asset.Size > 0 ? $"{session.CurrentVersion} → {release.Version} · {FormatSize(release.Asset.Size)}"
        : $"{session.CurrentVersion} → {release.Version}";

    /// <summary>Why the new version has to be installed by hand, if so.</summary>
    public string OfferHint(UpdateSession session) => session.Available switch
    {
        null => string.Empty,
        _ when !session.CanInstall => Pick("当前运行方式不支持自动安装，请从发布页面下载。", "This build cannot install updates by itself. Download it from the release page."),
        { CanVerify: false } => Pick("此版本没有提供校验信息，请从发布页面手动下载。", "This release cannot be verified automatically. Download it from the release page."),
        _ => string.Empty,
    };

    public string Progress(UpdateProgress? value) => value is not { } progress ? string.Empty : progress.Stage switch
    {
        UpdateStage.Downloading => FormatDownload(progress),
        UpdateStage.Verifying => Pick("正在校验下载的文件…", "Verifying the download…"),
        UpdateStage.Extracting => Pick("正在解压…", "Extracting…"),
        UpdateStage.WaitingForIdle => Pick("等待当前任务结束…", "Waiting for the current task to finish…"),
        UpdateStage.PreparingInstall => Pick("正在校验并准备新版本，完成后会自动重启…", "Verifying and preparing the new version. The app then restarts by itself…"),
        _ => Pick("正在重启…", "Restarting…"),
    };

    public string Describe(UpdateException error, bool canResume = false) => error.Kind switch
    {
        UpdateError.Network when canResume => Pick("下载中断，请检查网络后重试；会从已下载的部分继续。", "The download was interrupted. Check the connection and try again; it continues where it stopped."),
        UpdateError.Network => Pick("连接 GitHub 失败，请检查网络后重试。", "GitHub could not be reached. Check the connection and try again."),
        UpdateError.RateLimited when error.RetryAt is { } time => Pick($"当前网络访问 GitHub 过于频繁，请在 {time.ToLocalTime():HH:mm} 后重试。", $"This network reached GitHub's request limit. Try again after {time.ToLocalTime():HH:mm}."),
        UpdateError.RateLimited => Pick("当前网络访问 GitHub 过于频繁，请稍后重试。", "This network reached GitHub's request limit. Try again later."),
        UpdateError.Server => Pick("GitHub 返回了无法处理的内容，请稍后重试或从发布页面下载。", "GitHub sent an unexpected answer. Try again later or use the release page."),
        UpdateError.Unverifiable => Pick("此版本没有提供校验信息，请从发布页面手动下载。", "This release cannot be verified automatically. Download it from the release page."),
        UpdateError.Corrupt => Pick("下载的文件已损坏并已删除，请重新检查更新后再下载。", "The downloaded file was damaged and has been removed. Check for updates and download it again."),
        UpdateError.InvalidPackage => Pick("此版本的更新包有问题，无法安装。", "The package of this release is invalid and cannot be installed."),
        UpdateError.DiskFull => Pick("磁盘空间不足，请清理后重试。", "There is not enough free disk space."),
        UpdateError.InstallLocation => Pick("没有权限替换当前位置的应用。请把应用移动到有写入权限的文件夹（macOS 上是“应用程序”）后重试。", "The app cannot be replaced at its current location. Move it to a folder you can write to (the Applications folder on macOS) and try again."),
        UpdateError.Install => Pick($"安装没有开始，当前版本未改动：{error.Message}", $"The installation did not start and this version is unchanged: {error.Message}"),
        _ => Pick($"读写更新文件失败：{error.Message}", $"Update files could not be read or written: {error.Message}"),
    };

    private string FormatDownload(UpdateProgress progress)
    {
        string text = $"{FormatSize(progress.Completed)} / {FormatSize(progress.Total)}";
        if (progress.BytesPerSecond < 1) return text;
        text += $" · {FormatSize((long)progress.BytesPerSecond)}/s";
        double seconds = (progress.Total - progress.Completed) / progress.BytesPerSecond;
        if (seconds is < 1 or > 24 * 3600) return text;
        return text + (seconds < 60 ? Pick($" · 剩余 {Math.Ceiling(seconds):0} 秒", $" · {Math.Ceiling(seconds):0} s left")
            : Pick($" · 剩余 {Math.Ceiling(seconds / 60):0} 分钟", $" · {Math.Ceiling(seconds / 60):0} min left"));
    }

    public static string FormatSize(long bytes) => bytes switch
    {
        >= 1_000_000_000 => $"{bytes / 1_000_000_000d:0.0} GB",
        >= 1_000_000 => $"{bytes / 1_000_000d:0.0} MB",
        _ => $"{Math.Ceiling(bytes / 1000d):0} KB",
    };

    /// <summary>Release notes are Markdown; keep the words and drop the most common markup.</summary>
    public static string ToPlainText(string markdown)
    {
        string text = LinkPattern().Replace(markdown.ReplaceLineEndings("\n"), "$1");
        return MarkupPattern().Replace(text, string.Empty).Trim();
    }

    [GeneratedRegex(@"!?\[([^\]]*)\]\([^)]*\)")]
    private static partial Regex LinkPattern();

    [GeneratedRegex(@"^#{1,6} +|\*\*|`|<!--.*?-->", RegexOptions.Multiline)]
    private static partial Regex MarkupPattern();
}
