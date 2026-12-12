namespace UmamusumeWpfGui.Models;

public enum ActivityKind
{
    Queue,
    DeveloperPipeline,
    Connection,
    NativeOperation,
    ResourceReload,
    Shutdown,
}

public sealed record ActivitySnapshot(int ActiveCount, IReadOnlyDictionary<ActivityKind, int> Counts)
{
    public bool IsIdle => ActiveCount == 0;
}
