using System.IO;
using System.Text.Json.Serialization;
using System.Text.Json;

namespace DfgtControl;

public sealed class ProfileDocument
{
    [JsonRequired] public int SchemaVersion { get; set; } = 1;
    [JsonRequired] public List<Profile> Profiles { get; set; } = [];

    const int MaxBytes = 1024 * 1024;

    internal static ProfileDocument Load(string path, JsonSerializerOptions options)
    {
        using var stream = File.OpenRead(path);
        if (stream.Length > MaxBytes) throw new InvalidDataException("Profile file exceeds 1 MiB.");
        var document = JsonSerializer.Deserialize<ProfileDocument>(stream, options) ?? throw new InvalidDataException();
        document.Validate();
        return document;
    }

    internal void Save(string path, JsonSerializerOptions options)
    {
        Validate();
        var data = JsonSerializer.SerializeToUtf8Bytes(this, options);
        if (data.Length > MaxBytes) throw new InvalidDataException("Profile file exceeds 1 MiB.");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
        {
            stream.Write(data);
            stream.Flush(true);
        }
        if (File.Exists(path)) File.Replace(temporary, path, path + ".previous");
        else File.Move(temporary, path);
    }

    public void Validate()
    {
        if (SchemaVersion != 1 || Profiles is not { Count: >= 1 and <= 256 })
            throw new InvalidDataException("Unsupported or empty profile document.");
        var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in Profiles)
        {
            if (item == null || item.Id is not { Length: >= 1 and < 64 } ||
                !item.Id.All(c => char.IsAsciiLetterOrDigit(c) || c is '-' or '_' or '.') ||
                !ids.Add(item.Id) || item.Name is not { Length: >= 1 and <= 128 } ||
                item.Name.Contains('\0') || item.ExecutablePath == null ||
                item.ExecutablePath.Contains('\0') ||
                (item.ExecutablePath.Length != 0 && !Path.IsPathFullyQualified(item.ExecutablePath)))
                throw new InvalidDataException("Invalid profile name, identifier or game path.");
            if (item.RangeDegrees is < 40 or > 900 || item.BoundaryForce is < 0 or > 5000 ||
                item.OverallGain is < 0 or > 10000 || item.SpringGain is < 0 or > 10000 ||
                item.DamperGain is < 0 or > 10000 || item.FrictionGain is < 0 or > 10000 ||
                item.PeriodicGain is < 0 or > 10000)
                throw new InvalidDataException("Profile settings exceed the supported limits.");
        }
    }
}

public sealed class Profile
{
    [JsonRequired] public string Id { get; set; } = "";
    [JsonRequired] public string Name { get; set; } = "";
    public string ExecutablePath { get; set; } = "";
    [JsonRequired] public int RangeDegrees { get; set; } = 900;
    [JsonRequired] public int OverallGain { get; set; } = 10000;
    [JsonRequired] public int BoundaryForce { get; set; } = 3000;
    [JsonRequired] public int SpringGain { get; set; } = 10000;
    [JsonRequired] public int DamperGain { get; set; } = 10000;
    [JsonRequired] public int FrictionGain { get; set; } = 10000;
    [JsonRequired] public int PeriodicGain { get; set; } = 10000;

    public static Profile Desktop() => new() { Id = "desktop", Name = "Desktop" };
    public static Profile NewGame() => new()
    {
        Id = $"game-{Guid.NewGuid():N}"[..21],
        Name = "New game",
        RangeDegrees = 540
    };
}
