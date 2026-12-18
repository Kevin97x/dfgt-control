using Microsoft.Win32;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

namespace DfgtControl;

public partial class MainWindow : Window
{
    private readonly string profilePath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "DfgtControl", "profiles.json");
    private readonly JsonSerializerOptions jsonOptions = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase
    };
    private ProfileDocument document = new();
    private bool loading;
    private bool? lastAgentState;
    private readonly InputPreview preview = new();
    private readonly DispatcherTimer sampleTimer = new() { Interval = TimeSpan.FromMilliseconds(50) };
    private AxisSample? lastSample;

    public MainWindow()
    {
        InitializeComponent();
        LoadProfiles();
        RefreshAgentStatus();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
        timer.Tick += (_, _) => RefreshAgentStatus();
        timer.Start();
        sampleTimer.Tick += (_, _) => DisplayInput(preview.Read());
        Activated += PreviewChanged;
        Deactivated += PreviewChanged;
        Closed += (_, _) => { timer.Stop(); sampleTimer.Stop(); };
    }

    private void PreviewChanged(object? sender, EventArgs e)
    {
        if (!IsLoaded) return;
        sampleTimer.IsEnabled = Preview.IsExpanded && IsActive;
        DisplayInput(null);
    }

    private void DisplayInput(AxisSample? sample)
    {
        var status = !sampleTimer.IsEnabled ? "Paused" : sample.HasValue
            ? "Native DFGT · WinMM input" : "Waiting for one matching native WinMM device";
        if (sample == lastSample && InputState.Text == status) return;
        lastSample = sample;
        InputState.Text = status;
        Wheel.Visibility = Gas.Visibility = Brake.Visibility = sample.HasValue
            ? Visibility.Visible : Visibility.Hidden;
        WheelText.Text = "Steering";
        GasText.Text = "Accelerator";
        BrakeText.Text = "Brake";
        if (sample is not { } axes) return;
        Wheel.Value = axes.Steering;
        Gas.Value = axes.Accelerator;
        Brake.Value = axes.Brake;
        WheelText.Text = $"Steering  {axes.Steering:+0;-0;0}%";
        GasText.Text = $"Accelerator  {axes.Accelerator}%";
        BrakeText.Text = $"Brake  {axes.Brake}%";
    }

    private static bool AgentRunning()
    {
        var processes = Process.GetProcessesByName("DfgtAgent");
        foreach (var process in processes) process.Dispose();
        return processes.Length != 0;
    }

    private void LoadProfiles()
    {
        try
        {
            document = JsonSerializer.Deserialize<ProfileDocument>(
                File.ReadAllText(profilePath), jsonOptions) ?? throw new InvalidDataException();
            document.Validate();
        }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
        {
            document = new ProfileDocument { Profiles = [Profile.Desktop()] };
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
        {
            // A read failure is not permission to move or replace a user's profiles.
            SaveStatus.Text = "Profiles could not be loaded. Editing is disabled. Check access, schema and limits.";
            AddButton.IsEnabled = SaveActions.IsEnabled = Editor.IsEnabled = false;
            StartAgent.IsEnabled = false;
            return;
        }
        // Recognize the original built-in display name without modifying IDs,
        // settings or custom profile names. Persist only on explicit Save.
        foreach (var profile in document.Profiles)
            if (profile.Id == "desktop" && profile.Name == "Escritorio")
                profile.Name = "Desktop";
        ProfilesList.ItemsSource = document.Profiles;
        ProfilesList.SelectedIndex = 0;
    }

    private void RefreshAgentStatus()
    {
        var running = AgentRunning();
        StartAgent.Visibility = running ? Visibility.Collapsed : Visibility.Visible;
        if (lastAgentState == running) return;
        lastAgentState = running;
        AgentStatus.Text = running ? "Agent running" : "Agent stopped";
        AgentDot.Fill = running ? (Brush)FindResource("AccentBrush") : Brushes.LightCoral;
    }

    private void StartAgent_Click(object sender, RoutedEventArgs e)
    {
        if (!AgentRunning() && MessageBox.Show(this,
                "The agent may start a broker and attach the wheel. Do not restart after a fault or uncertain stop. Continue?",
                "Start tray agent", MessageBoxButton.YesNo, MessageBoxImage.Warning,
                MessageBoxResult.No) == MessageBoxResult.Yes)
        {
            try
            {
                var agent = Path.Combine(AppContext.BaseDirectory, "DfgtAgent.exe");
                using var launched = Process.Start(new ProcessStartInfo(agent)
                {
                    UseShellExecute = false,
                    WorkingDirectory = AppContext.BaseDirectory
                });
            }
            catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException)
            {
                SaveStatus.Text = "Agent could not start. " + ex.Message;
            }
        }
        RefreshAgentStatus();
    }

    private Profile? Selected => ProfilesList.SelectedItem as Profile;

    private void ProfilesList_OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Selected is not { } profile) return;
        loading = true;
        ProfileName.Text = profile.Name;
        ExecutablePath.Text = profile.ExecutablePath;
        Range.Value = profile.RangeDegrees;
        Overall.Value = profile.OverallGain / 100d;
        Boundary.Value = profile.BoundaryForce / 50d;
        Spring.Value = profile.SpringGain / 100d;
        Damper.Value = profile.DamperGain / 100d;
        Friction.Value = profile.FrictionGain / 100d;
        Periodic.Value = profile.PeriodicGain / 100d;
        loading = false;
        UpdateLabels();
    }

    private void CopyEditorTo(Profile profile)
    {
        profile.Name = string.IsNullOrWhiteSpace(ProfileName.Text)
            ? "Unnamed" : ProfileName.Text.Trim();
        profile.ExecutablePath = ExecutablePath.Text;
        profile.RangeDegrees = (int)Range.Value;
        profile.OverallGain = (int)Overall.Value * 100;
        profile.BoundaryForce = (int)Boundary.Value * 50;
        profile.SpringGain = (int)Spring.Value * 100;
        profile.DamperGain = (int)Damper.Value * 100;
        profile.FrictionGain = (int)Friction.Value * 100;
        profile.PeriodicGain = (int)Periodic.Value * 100;
    }

    private void Save_OnClick(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } profile) return;
        CopyEditorTo(profile);
        try
        {
            document.Save(profilePath, jsonOptions);
            ProfilesList.Items.Refresh();
            SaveStatus.Text = "Saved · application may wait for active effects to stop";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            SaveStatus.Text = "Save failed. " + ex.Message;
        }
    }

    private void AddProfile_OnClick(object sender, RoutedEventArgs e)
    {
        if (document.Profiles.Count >= 256)
        {
            SaveStatus.Text = "The maximum is 256 profiles.";
            return;
        }
        if (Selected is { } current) CopyEditorTo(current);
        var profile = Profile.NewGame();
        document.Profiles.Add(profile);
        ProfilesList.Items.Refresh();
        ProfilesList.SelectedItem = profile;
    }

    private void DeleteProfile_OnClick(object sender, RoutedEventArgs e)
    {
        if (Selected is not { } profile || profile.Id == "desktop") return;
        document.Profiles.Remove(profile);
        ProfilesList.Items.Refresh();
        ProfilesList.SelectedIndex = 0;
        SaveStatus.Text = "Select Save profile to confirm";
    }

    private void BrowseExecutable_OnClick(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog
        {
            Filter = "Applications (*.exe)|*.exe",
            CheckFileExists = true,
            Title = "Select game executable"
        };
        if (dialog.ShowDialog(this) == true)
            ExecutablePath.Text = dialog.FileName;
    }

    private void Range_OnValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!loading) UpdateLabels();
    }

    private void Percent_OnValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!loading) UpdateLabels();
    }

    private void UpdateLabels()
    {
        if (!IsInitialized ||
            RangeValue is null ||
            OverallValue is null ||
            BoundaryValue is null ||
            SpringValue is null ||
            DamperValue is null ||
            FrictionValue is null ||
            PeriodicValue is null) return;
        RangeValue.Text = $"{(int)Range.Value}°";
        OverallValue.Text = $"{(int)Overall.Value}%";
        BoundaryValue.Text = $"{(int)Boundary.Value}%";
        SpringValue.Text = $"{(int)Spring.Value}%";
        DamperValue.Text = $"{(int)Damper.Value}%";
        FrictionValue.Text = $"{(int)Friction.Value}%";
        PeriodicValue.Text = $"{(int)Periodic.Value}%";
    }
}
