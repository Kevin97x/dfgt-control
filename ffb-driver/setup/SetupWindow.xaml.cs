using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Windows;

namespace DfgtSetup;

internal enum TaskKind { Install, Repair, Upgrade, Rollback, Remove }

internal static class Bundle
{
    internal static readonly string ProgramFiles = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
    static readonly Assembly Assembly = typeof(Bundle).Assembly;
    static readonly string[] Files = [
        "bin/x64/DfgtDirectInputFfb.dll", "bin/x86/DfgtDirectInputFfb.dll",
        "bin/x64/DfgtFfbBroker.exe", "bin/x64/DfgtAgent.exe", "bin/x64/DfgtControl.exe",
        "scripts/InstallPreflight.ps1", "scripts/UninstallOwnership.ps1",
        "scripts/MaintenanceSafety.ps1",
        "scripts/Install-DfgtFfb.ps1", "scripts/Uninstall-DfgtFfb.ps1"
    ];

    static Stream Read(string name) => Assembly.GetManifestResourceStream(name)
        ?? throw new InvalidDataException("This development build has no complete release payload.");

    internal static string Verify()
    {
        using var data = Read("release-manifest.json");
        using var manifest = JsonDocument.Parse(data);
        var root = manifest.RootElement;
        if (root.GetProperty("schemaVersion").GetInt32() != 1)
            throw new InvalidDataException("Unsupported release format.");
        foreach (var name in Files)
        {
            var entry = root.GetProperty("files").EnumerateArray().Single(
                f => f.GetProperty("path").GetString()?.Replace('\\','/') == name);
            using var stream = Read(name);
            if (!Convert.ToHexString(SHA256.HashData(stream)).Equals(entry.GetProperty("sha256").GetString(),
                    StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Embedded file failed verification: {name}");
        }
        foreach (var (resource, name) in new[] { ("worker", "Maintenance.ps1"), ("Recovery.ps1", "Recovery.ps1") })
        {
            var entry = root.GetProperty("setupFiles").EnumerateArray().Single(
                f => f.GetProperty("path").GetString() == name);
            using var stream = Read(resource);
            if (!Convert.ToHexString(SHA256.HashData(stream)).Equals(entry.GetProperty("sha256").GetString(),
                    StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Embedded setup file failed verification: {name}");
        }
        var version = root.GetProperty("version").GetString() ?? "";
        if (!Valid(version)) throw new InvalidDataException("Invalid package version.");
        return version;
    }

    static bool Valid(string s) => Regex.IsMatch(s, @"\A\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?\z")
        && Version.TryParse(s.Split('-')[0], out _);

    internal static string? Installed()
    {
        var path = Path.Combine(ProgramFiles, "DfgtControl", "install-manifest.json");
        if (!File.Exists(path)) return null;
        using var doc = JsonDocument.Parse(File.ReadAllBytes(path));
        return doc.RootElement.TryGetProperty("version", out var v) ? v.GetString() ?? "unversioned" : "unversioned";
    }

    static bool IsUpgrade(string current, string next)
    {
        var a = current.Split('-', 2);
        var b = next.Split('-', 2);
        int comparison = Version.Parse(b[0]).CompareTo(Version.Parse(a[0]));
        if (comparison != 0) return comparison > 0;
        if (a.Length == 1) return false;
        if (b.Length == 1) return true;
        // Only advance within an explicitly numbered preview channel.
        var oldTag = Regex.Match(a[1], @"\A(alpha|beta|rc)\.?([0-9]+)\z");
        var newTag = Regex.Match(b[1], @"\A(alpha|beta|rc)\.?([0-9]+)(?:\.review[0-9]+)?\z");
        return oldTag.Success && newTag.Success && oldTag.Groups[1].Value == newTag.Groups[1].Value &&
            uint.TryParse(oldTag.Groups[2].Value, out var from) &&
            uint.TryParse(newTag.Groups[2].Value, out var to) && to > from;
    }

    internal static TaskKind[] Choices(string? current, string next)
    {
        if (current == null) return [TaskKind.Install];
        if (current == next) return [TaskKind.Repair, TaskKind.Rollback, TaskKind.Remove];
        if (current == "unversioned" || (Valid(current) && IsUpgrade(current, next)))
            return [TaskKind.Upgrade, TaskKind.Rollback, TaskKind.Remove];
        return [TaskKind.Rollback, TaskKind.Remove];
    }

    internal static async Task Apply(TaskKind task)
    {
        // Fresh protected staging. Never execute scripts from the download directory.
        var stage = Path.Combine(ProgramFiles, "DfgtSetup-" + Guid.NewGuid().ToString("N"));
        if ((File.GetAttributes(ProgramFiles) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("Unexpected installation parent.");
        Directory.CreateDirectory(stage);
        try
        {
            foreach (var name in Files.Append("release-manifest.json").Append("worker").Append("Recovery.ps1"))
            {
                var path = Path.Combine(stage, name == "worker" ? "Maintenance.ps1" : name);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                using var input = Read(name);
                using var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                await input.CopyToAsync(output);
            }
            var system = Environment.SystemDirectory;
            var pwsh = Path.Combine(ProgramFiles, @"PowerShell\7\pwsh.exe");
            var shell = File.Exists(pwsh) ? pwsh : Path.Combine(system, @"WindowsPowerShell\v1.0\powershell.exe");
            var start = new ProcessStartInfo(shell)
            {
                UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = stage,
                RedirectStandardError = true, RedirectStandardOutput = true
            };
            start.Environment["PSModulePath"] = Path.Combine(Path.GetDirectoryName(shell)!, "Modules")
                + ";" + Path.Combine(system, @"WindowsPowerShell\v1.0\Modules");
            start.Environment["PATH"] = system + ";" + Path.GetDirectoryName(system);
            start.Environment["ProgramFiles"] = ProgramFiles;
            foreach (var arg in new[] {"-NoProfile", "-NonInteractive", "-File", Path.Combine(stage, "Maintenance.ps1"), "-Action", task.ToString()})
                start.ArgumentList.Add(arg);
            using var process = Process.Start(start) ?? throw new IOException("Cannot start Windows PowerShell.");
            var error = process.StandardError.ReadToEndAsync();
            var outputText = process.StandardOutput.ReadToEndAsync();
            await process.WaitForExitAsync();
            var stdout = await outputText;
            var reason = (await error).Trim();
            // Program Files is already checked above and is administrator-writable only.
            var logPath = Path.Combine(ProgramFiles, "DfgtSetup-" + Guid.NewGuid().ToString("N") + ".log");
            using (var log = new StreamWriter(new FileStream(logPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read)))
            {
                await log.WriteLineAsync($"{DateTimeOffset.UtcNow:O} {task} exit={process.ExitCode}");
                await log.WriteLineAsync(stdout);
                await log.WriteLineAsync(reason);
            }
            if (process.ExitCode != 0) throw new IOException($"Maintenance failed. Log: {logPath}\n{reason}");
        }
        finally
        {
            Directory.Delete(stage, true);
        }
    }
}

public partial class SetupWindow : Window
{
    bool busy;
    public SetupWindow()
    {
        InitializeComponent();
        var version = Bundle.Verify();
        var current = Bundle.Installed();
        Versions.Text = $"Installed   {current ?? "None"}      •      Package   {version}      •      x64 Windows";
        Action.ItemsSource = Bundle.Choices(current, version);
        Action.SelectedIndex = 0;
        Closing += (_, e) => e.Cancel = busy;
    }

    void Update(object sender, RoutedEventArgs args)
    {
        if (Action.SelectedItem is not TaskKind choice) return;
        Description.Text = choice switch
        {
            TaskKind.Install => "Install both DirectInput providers, the broker, tray agent and profile editor.",
            TaskKind.Repair => "Verify ownership, back up and refresh the same version. Modified files block repair.",
            TaskKind.Upgrade => "Save the current runtime and replace all five components. For an unversioned installation, verify the previous version manually first.",
            TaskKind.Rollback => "Restore the last pre-upgrade runtime and refresh registration. This does not restore legacy drivers or import registry files.",
            _ => "Back up the runtime and remove only verified DFGT Control files and registrations."
        };
        Status.Text = "Windows will request approval for system changes.";
        Apply.IsEnabled = Ready.IsChecked == true && !busy;
    }

    void Exit_Click(object sender, RoutedEventArgs args) => Close();

    async void Apply_Click(object sender, RoutedEventArgs args)
    {
        if (busy || Ready.IsChecked != true || Action.SelectedItem is not TaskKind choice) return;
        busy = true;
        Apply.IsEnabled = Action.IsEnabled = Ready.IsEnabled = Exit.IsEnabled = false;
        Status.Text = "Checking ownership and package integrity. Keep the wheel disconnected.";
        try
        {
            var start = new ProcessStartInfo(Environment.ProcessPath!)
            {
                UseShellExecute = true, Verb = "runas", WorkingDirectory = Environment.SystemDirectory
            };
            start.ArgumentList.Add("--apply");
            start.ArgumentList.Add(choice.ToString());
            start.ArgumentList.Add(WindowsIdentity.GetCurrent().User!.Value);
            using var child = Process.Start(start) ?? throw new IOException("Setup did not start.");
            await child.WaitForExitAsync();
            Status.Text = child.ExitCode == 0 ? $"{choice} completed. Keep power disconnected pending verification."
                : "Setup stopped. Check the error and recovery files before retrying.";
        }
        catch (Exception ex) { Status.Text = ex.Message; }
        finally { busy = false; Exit.IsEnabled = true; }
    }

    [STAThread]
    public static int Main(string[] args)
    {
        try
        {
            if (args is ["--verify"]) { Bundle.Verify(); return 0; }
            if (args is ["--self-test"])
                return Bundle.Choices(null, "0.4.0").SequenceEqual([TaskKind.Install])
                    && Bundle.Choices("0.4.0", "0.4.0").Contains(TaskKind.Repair)
                    && Bundle.Choices("0.3.0", "0.4.0").Contains(TaskKind.Upgrade)
                    && !Bundle.Choices("0.5.0", "0.4.0").Contains(TaskKind.Upgrade)
                    && !Bundle.Choices("damaged", "0.4.0").Contains(TaskKind.Upgrade)
                    && Bundle.Choices("0.1.0-alpha.3", "0.1.0-alpha.4").Contains(TaskKind.Upgrade)
                    && Bundle.Choices("0.1.0-alpha.3", "0.1.0-alpha.4.review2").Contains(TaskKind.Upgrade)
                    && !Bundle.Choices("0.1.0-alpha.10", "0.1.0-alpha.4").Contains(TaskKind.Upgrade)
                    && Bundle.Choices("unversioned", "0.4.0").Contains(TaskKind.Upgrade)
                    ? 0 : 1;
            if (args is ["--apply", var action, var sid] && Enum.TryParse<TaskKind>(action, out var task))
            {
                using var user = WindowsIdentity.GetCurrent();
                if (user.User?.Value != sid || !new WindowsPrincipal(user).IsInRole(WindowsBuiltInRole.Administrator))
                    throw new UnauthorizedAccessException("Use the original installation account with administrative approval.");
                using var mutex = new Mutex(true, @"Global\DfgtControlSetup", out var owner);
                if (!owner || !Bundle.Choices(Bundle.Installed(), Bundle.Verify()).Contains(task))
                    throw new InvalidOperationException("Setup is busy or the installed version changed.");
                if (MessageBox.Show($"{task} DFGT Control? Confirm that USB and motor power are disconnected.",
                    "Administrator confirmation", MessageBoxButton.YesNo, MessageBoxImage.Warning,
                    MessageBoxResult.No) != MessageBoxResult.Yes) return 2;
                Bundle.Apply(task).GetAwaiter().GetResult();
                return 0;
            }
            if (args.Length != 0) return 2;
            return new Application().Run(new SetupWindow());
        }
        catch (Exception ex)
        {
            if (args is not ["--verify"] and not ["--self-test"]) MessageBox.Show(ex.Message, "DFGT Control setup stopped", MessageBoxButton.OK, MessageBoxImage.Error);
            return 1;
        }
    }
}
