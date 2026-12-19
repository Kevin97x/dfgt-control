using DfgtControl;
using System.Text.Json;

static void Require(bool ok, string check)
{
    if (!ok) throw new InvalidOperationException(check);
}

var options = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
static ProfileDocument Initial() => new() { Profiles = [Profile.Desktop()] };
var testDir = Directory.CreateTempSubdirectory("DfgtProfiles-");
try
{
    var file = Path.Combine(testDir.FullName, "profiles.json");
    var original = Initial();
    original.Save(file, options);
    var baseline = File.ReadAllText(file);
    Require(ProfileDocument.Load(file, options).Profiles.Count == 1, "Saved profile unavailable");
    var large = Path.Combine(testDir.FullName, "large.json");
    File.WriteAllText(large, baseline + new string(' ', 1024 * 1024));
    try { ProfileDocument.Load(large, options); throw new Exception("Oversized input accepted"); }
    catch (InvalidDataException) { }
    foreach (var mutate in new Action<ProfileDocument>[]
    {
        d => d.SchemaVersion++,
        d => d.Profiles.Clear(),
        d => d.Profiles.Add(Profile.Desktop()),
        d => d.Profiles.Add(new Profile { Id = "DESKTOP", Name = "Duplicate" }),
        d => d.Profiles[0].ExecutablePath = @"C:\" + new string('a', 1024 * 1024),
        d => d.Profiles.Add(null!),
        d => d.Profiles = null!,
        d => d.Profiles[0].Name = new string('x', 129),
        d => d.Profiles[0].Id = "bad/id",
        d => d.Profiles[0].ExecutablePath = "relative.exe",
        d => d.Profiles[0].BoundaryForce = 5001,
        d => d.Profiles[0].RangeDegrees = 39,
        d => d.Profiles[0].RangeDegrees = 901,
        d => d.Profiles[0].OverallGain = 10001,
        d => d.Profiles[0].DamperGain = -1,
        d => d.Profiles[0].PeriodicGain = 10001,
        d => d.Profiles[0].SpringGain = -1,
        d => d.Profiles[0].FrictionGain = 10001,
        d => d.Profiles.AddRange(Enumerable.Range(0, 256).Select(_ => Profile.NewGame()))
    })
    {
        var invalid = Initial();
        mutate(invalid);
        try { invalid.Save(file, options); throw new Exception("Invalid profile accepted"); }
        catch (InvalidDataException) { }
        Require(File.ReadAllText(file) == baseline, "Invalid save replaced a valid file");
    }
    try
    {
        JsonSerializer.Deserialize<ProfileDocument>("""{"schemaVersion":1,"profiles":[{"id":"desktop"}]}""", options);
        throw new Exception("Missing parameters accepted");
    }
    catch (JsonException) { }
    original.Profiles.Add(Profile.NewGame());
    original.Save(file, options);
    Require(File.ReadAllText(file + ".previous") == baseline, "Previous profile lost");
    var second = File.ReadAllText(file);
    original.Profiles[0].RangeDegrees = 40;
    original.Save(file, options);
    Require(File.ReadAllText(file + ".previous") == second, "Second replacement failed");
}
finally { testDir.Delete(true); }

// Pure arithmetic only. No WinMM enumeration or agent launch.
Require(AxisSample.Decode(32768, 65535, 65535) == new AxisSample(0, 0, 0), "Neutral");
Require(AxisSample.Decode(0, 0, 65535) == new AxisSample(-100, 100, 0), "Left / gas");
Require(AxisSample.Decode(65535, 65535, 0) == new AxisSample(100, 0, 100), "Right / brake");
Require(AxisSample.Decode(65536, 0, 0) == null && AxisSample.Decode(0, uint.MaxValue, 0) == null
    && AxisSample.Decode(0, 0, 65536) == null, "Range");
Console.WriteLine("Profile validation, backup, preservation and axis decoding passed.");
