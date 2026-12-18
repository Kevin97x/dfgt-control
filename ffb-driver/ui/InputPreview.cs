using System.Runtime.InteropServices;

namespace DfgtControl;

// WinMM axes from the inbox-HID reference capture in INPUT-MAPPING.md.
// DirectInput uses different pedal slots. Do not reuse its mapping here.
internal readonly record struct AxisSample(int Steering, int Accelerator, int Brake)
{
    internal static AxisSample? Decode(uint x, uint y, uint z)
    {
        if (x > 65535 || y > 65535 || z > 65535) return null;
        static int Percent(uint value) => (int)((value * 100 + 32767) / 65535);
        return new AxisSample((int)((x * 200 + 32767) / 65535) - 100, Percent(65535 - y), Percent(65535 - z));
    }
}

internal sealed class InputPreview
{
    // Fixed WinMM JOYCAPSW and JOYINFOEX layouts. Read only the fields used.
    [StructLayout(LayoutKind.Explicit, Size = 728)]
    struct Caps
    {
        [FieldOffset(0)] internal ushort Manufacturer;
        [FieldOffset(2)] internal ushort Product;
        [FieldOffset(68)] internal uint XMin;
        [FieldOffset(72)] internal uint XMax;
        [FieldOffset(76)] internal uint YMin;
        [FieldOffset(80)] internal uint YMax;
        [FieldOffset(84)] internal uint ZMin;
        [FieldOffset(88)] internal uint ZMax;
        [FieldOffset(136)] internal uint Axes;
    }

    [StructLayout(LayoutKind.Explicit, Size = 52)]
    struct Position
    {
        [FieldOffset(0)] internal uint Size;
        [FieldOffset(4)] internal uint Flags;
        [FieldOffset(8)] internal uint X;
        [FieldOffset(12)] internal uint Y;
        [FieldOffset(16)] internal uint Z;
    }

    [DllImport("winmm.dll", ExactSpelling = true)]
    static extern uint joyGetNumDevs();
    [DllImport("winmm.dll", ExactSpelling = true)]
    static extern uint joyGetDevCapsW(nuint device, out Caps caps, uint size);
    [DllImport("winmm.dll", ExactSpelling = true)]
    static extern uint joyGetPosEx(uint device, ref Position position);

    static bool Matches(uint id) =>
        joyGetDevCapsW(id, out var c, (uint)Marshal.SizeOf<Caps>()) == 0 &&
        c.Manufacturer == 0x046D && c.Product == 0xC29A && c.Axes == 3 &&
        c.XMin == 0 && c.YMin == 0 && c.ZMin == 0 &&
        c.XMax == 65535 && c.YMax == 65535 && c.ZMax == 65535;

    uint? selected;
    long nextScan;

    internal AxisSample? Read()
    {
        long now = Environment.TickCount64;
        if (now >= nextScan)
        {
            nextScan = now + 1000;
            selected = null;
            uint count = Math.Min(16u, joyGetNumDevs());
            for (uint id = 0; id < count; ++id)
            {
                if (!Matches(id)) continue;
                if (selected.HasValue) { selected = null; return null; }
                selected = id;
            }
        }
        if (selected is not uint device) return null;
        var pos = new Position { Size = (uint)Marshal.SizeOf<Position>(), Flags = 7 };
        if (joyGetPosEx(device, ref pos) != 0 || !Matches(device))
        {
            selected = null;
            return null;
        }
        return AxisSample.Decode(pos.X, pos.Y, pos.Z);
    }
}
