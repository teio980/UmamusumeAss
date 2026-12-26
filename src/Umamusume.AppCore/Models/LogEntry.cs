using System;

namespace Umamusume.AppCore.Models;

public enum LogEntryKind
{
    Normal,
    Success,
    Warning,
    Error,
    System,
}

public sealed record LogEntry(
    DateTime Timestamp,
    LogEntryKind Kind,
    string Message,
    string? Category = null)
{
    public string FormatLine() =>
        FormattableString.Invariant($"[{Timestamp:yyyy-MM-dd HH:mm:ss.fff}] [{Kind,-7}] [{Category}] {Message}");
}
