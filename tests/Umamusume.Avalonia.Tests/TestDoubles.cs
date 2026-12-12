using Umamusume.AppCore.Models;
using Umamusume.AppCore.Services;
using Umamusume.CoreBridge;

namespace Umamusume.Avalonia.Tests;

    internal sealed class MemorySettings(ConnectionSettings initial) : ISettingsService
    {
        public ConnectionSettings Value { get; private set; } = initial;
        public ConnectionSettings Load() => Value;
        public void Save(ConnectionSettings settings) => Value = settings;
    }

    internal sealed class FakeAutomationService : IUmaAutomationService
    {
        public bool IsInitialized => false;
        public bool IsConnected => false;
        public bool IsBusy => false;
        public bool RequiresRestartForMaintenance { get; set; }
        public string? NativeCoreVersion => "1.0.0";
        public string? ResourcePath => null;
        public Umamusume.AppCore.Platform.ResourceWorkspace? ActiveResourceWorkspace => null;
        public DeviceSessionIdentity? ActiveDeviceIdentity => null;
        public IUmaService CoreService => throw new NotImplementedException();
        public string CurrentStatus => string.Empty;
        public ConnectedDeviceInfo? CurrentDevice => null;

#pragma warning disable CS0067
        public event Action<string>? StatusChanged;
        public event Action<bool>? BusyChanged;
        public event Action<CapturedScreenshot>? ScreenshotCaptured;
        public event Action<string>? ResourcesChanged;
#pragma warning restore CS0067

        public int MaintenanceCallCount { get; private set; }
        public TaskCompletionSource<bool>? MaintenanceEntered { get; set; }
        public TaskCompletionSource<bool>? MaintenanceRelease { get; set; }

        public Task InitializeAsync(CancellationToken cancellationToken = default) => Task.CompletedTask;
        public string ResolveActiveResourcePath(string sourcePath) => sourcePath;
        public Task<bool> SaveResourceTextAsync(string path, string text, CancellationToken cancellationToken = default) => Task.FromResult(true);
        public Task<bool> SaveResourceBytesAsync(string path, ReadOnlyMemory<byte> bytes, CancellationToken cancellationToken = default) => Task.FromResult(true);
        public Task<bool> ConnectAsync(string adbPath, string serial, string profile = "General", CancellationToken cancellationToken = default) => Task.FromResult(true);
        public Task DisconnectAsync(CancellationToken cancellationToken = default) => Task.CompletedTask;
        public Task<CapturedScreenshot?> CaptureScreenshotAsync(CancellationToken cancellationToken = default) => Task.FromResult<CapturedScreenshot?>(null);
        public Task<TextRecognitionResult?> RecognizeOcrAsync(CapturedScreenshot? screenshot = null, string language = "eng", CancellationToken cancellationToken = default) => Task.FromResult<TextRecognitionResult?>(null);
        public Task<bool> StartGameAndRecognizeHomeAsync(CancellationToken cancellationToken = default) => Task.FromResult(true);
        public Task<T> RunExclusiveAsync<T>(Func<CancellationToken, Task<T>> operation, CancellationToken cancellationToken = default) => operation(cancellationToken);
        public async Task<T> RunMaintenanceWhenIdleAsync<T>(Func<CancellationToken, Task<T>> operation, CancellationToken cancellationToken = default)
        {
            MaintenanceCallCount++;
            MaintenanceEntered?.TrySetResult(true);
            if (MaintenanceRelease is not null)
                await MaintenanceRelease.Task.WaitAsync(cancellationToken);
            return await operation(cancellationToken);
        }
        public void ActivateResourceWorkspace(Umamusume.AppCore.Platform.ResourceWorkspace workspace) { }
        public void RequireRestartAfterMaintenanceFailure(string reason) { }
        public Task<UmaTaskQueueRunResult> RunTaskQueueAsync(IReadOnlyList<UmaTaskRequest> requests, Action<UmaTaskQueueEvent>? progress = null, CancellationToken cancellationToken = default) => Task.FromResult(new UmaTaskQueueRunResult(true, false, 0, 0, 0, ""));
        public void CancelCurrentOperation() { }
        public ValueTask DisposeAsync() => ValueTask.CompletedTask;
    }
