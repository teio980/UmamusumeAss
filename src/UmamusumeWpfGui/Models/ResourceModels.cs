namespace UmamusumeWpfGui.Models;

public sealed record ResourceRevision(string Version, string BaseTreeSha256, string ViewTreeSha256);

public sealed record ResourceCandidate(
    ResourceRevision Revision,
    string BaseDirectory,
    string CompositeDirectory,
    string PointerPath);
