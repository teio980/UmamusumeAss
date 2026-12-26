using System;
using System.Collections.Generic;
using Umamusume.AppCore.Models;

namespace Umamusume.AppCore.Services;

public interface ILogService
{
    event Action<LogEntry>? LogReceived;
    IReadOnlyList<LogEntry> Entries { get; }
    void Log(string message, LogEntryKind kind = LogEntryKind.Normal, string? category = null, string? screenshotPath = null);
    void Clear();
}

public sealed class LogService(string? logPath = null) : ILogService
{
    private readonly List<LogEntry> _entries = [];
    private readonly object _lock = new();
    private const int MaxEntries = 2000;
    private const long MaxLogBytes = 5 * 1024 * 1024;
    private string? _errorLog;
    private int _remainingLines;

    public event Action<LogEntry>? LogReceived;

    public IReadOnlyList<LogEntry> Entries
    {
        get
        {
            lock (_lock)
            {
                return _entries.ToArray();
            }
        }
    }

    public void Log(string message, LogEntryKind kind = LogEntryKind.Normal, string? category = null, string? screenshotPath = null)
    {
        var entry = new LogEntry(DateTime.Now, kind, message, category);
        lock (_lock)
        {
            if (_entries.Count >= MaxEntries)
            {
                _entries.RemoveRange(0, 100);
            }
            _entries.Add(entry);
            if (logPath is not null)
                Persist(logPath, entry, screenshotPath);
        }
        LogReceived?.Invoke(entry);
    }

    // Write in the same order as the in-memory log. Close each write so a
    // crash or forced shutdown does not lose the last diagnostic messages.
    private void Persist(string path, LogEntry entry, string? screenshotPath)
    {
        try
        {
            var directory = Path.GetDirectoryName(path)!;
            Directory.CreateDirectory(directory);
            var latest = new FileInfo(path);
            if (latest.Exists && latest.Length >= MaxLogBytes)
                File.Move(path, Path.Combine(directory, "previous.log"), overwrite: true);

            var line = entry.FormatLine() + Environment.NewLine;
            File.AppendAllText(path, line);
            if (screenshotPath is not null)
            {
                // Never use an arbitrary path from a diagnostic as a write target.
                var name = Path.GetFileName(screenshotPath);
                var image = Path.Combine(directory, "screenshots", name);
                if (!name.StartsWith("uma-error-", StringComparison.Ordinal)
                    || !name.EndsWith(".png", StringComparison.Ordinal)
                    || !string.Equals(Path.GetFullPath(screenshotPath), Path.GetFullPath(image),
                        OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal)
                    || !File.Exists(image))
                    return;
                var destination = Path.ChangeExtension(image, ".log");
                using var stream = new FileStream(destination, FileMode.CreateNew, FileAccess.Write, FileShare.Read);
                using var writer = new StreamWriter(stream);
                foreach (var item in _entries.TakeLast(301))
                    writer.WriteLine(item.FormatLine());
                // Native screenshot notifications can precede the actual error.
                _errorLog = destination;
                _remainingLines = 30;
            }
            else if (_errorLog is not null && _remainingLines > 0)
            {
                File.AppendAllText(_errorLog, line);
                --_remainingLines;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
            // Logging must keep working in memory if disk access fails.
            System.Diagnostics.Debug.WriteLine(ex.Message);
        }
    }

    public void Clear()
    {
        lock (_lock)
        {
            _entries.Clear();
            _errorLog = null;
        }
    }
}
