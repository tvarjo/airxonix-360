param(
    [Parameter(Mandatory = $true)][string] $Folder,
    [Parameter(Mandatory = $true)][string] $OutputPath
)

$ErrorActionPreference = 'Stop'
$reference = Join-Path $Folder 'program.exe'
$originalDigest = '438afaad4bc584c0fee6d46fad9a98b69a288d37b2cf21e650f041dcb2735120'
if ((Get-FileHash -LiteralPath $reference).Hash -ne $originalDigest) {
    throw 'program.exe differs from the supported Windows release.'
}

Add-Type @'
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

public static class AirXonixMeshCapture
{
    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr window, int id);

    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, IntPtr wparam, IntPtr lparam);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool ReadProcessMemory(
        IntPtr process, IntPtr address, [Out] byte[] bytes, UIntPtr length, out UIntPtr read);

    private static byte[] Read(IntPtr process, long address, int size)
    {
        var bytes = new byte[size];
        UIntPtr read;
        if (!ReadProcessMemory(process, new IntPtr(address), bytes, (UIntPtr)size, out read) ||
            read.ToUInt64() != (ulong)size)
            throw new Win32Exception(Marshal.GetLastWin32Error());
        return bytes;
    }

    public static void Write(IntPtr process, long imageBase, string file)
    {
        // Pointers to the renderer's models, located in the shipped PE by Ghidra.
        string[] names = {
            "body", "rotor", "glow", "ball0", "ball1", "ball2", "ball3",
            "mine", "digger", "pursuer", "trail", "burned",
            "bonus0", "bonus1", "bonus2", "bonus3", "bonus4", "bonus5",
            "new", "options", "scores", "help", "exit", "title",
            "complete", "game-over", "game", "pause-quit", "pause-save", "pause-load", "pause-continue"
        };
        uint[] locations = {
            0x57fef0, 0x57ee38, 0x5aff6c, 0x57dbb0, 0x57dbb4, 0x57dbb8, 0x57dbbc,
            0x579a18, 0x57dd98, 0x57dda4, 0x57dda0, 0x57dbac,
            0x57da4c, 0x57da50, 0x57da54, 0x57da58, 0x57da5c, 0x57da60,
            0x5aff34, 0x5aff38, 0x5aff3c, 0x5aff40, 0x5aff48, 0x5aff44,
            0x579a28, 0x579a34, 0x579a3c, 0x579a38, 0x579a40, 0x579a48, 0x579a44
        };
        // The game only converts some source meshes to draw vertices while playing a level.
        // FUN_00401610 reads the 32-byte source vertices from these model objects.
        uint[] templates = {
            0, 0, 0, 0x5799c8, 0x5799cc, 0x5799d0, 0x5799d4, 0x57febc, 0, 0, 0, 0,
            0x57ee20, 0x57ee24, 0x57ee28, 0x57ee2c, 0x57ee30, 0x57ee34, 0, 0, 0, 0, 0, 0,
            0, 0x579a00, 0, 0, 0, 0, 0
        };
        using (var buffer = new MemoryStream())
        using (var writer = new BinaryWriter(buffer, Encoding.ASCII)) {
            writer.Write(Encoding.ASCII.GetBytes("AXM2"));
            writer.Write(names.Length);
            for (int mesh = 0; mesh < names.Length; mesh++) {
                uint address = BitConverter.ToUInt32(Read(process, imageBase + locations[mesh] - 0x400000, 4), 0);
                if (address < 0x10000)
                    throw new InvalidDataException(names[mesh] + " has not been loaded in the original game.");
                int count = BitConverter.ToInt32(Read(process, address, 4), 0);
                if (count < 3 || count > 2048)
                    throw new InvalidDataException(names[mesh] + " has an invalid vertex count: " + count);
                writer.Write(count);
                if (templates[mesh] != 0) {
                    uint model = BitConverter.ToUInt32(Read(process, imageBase + templates[mesh] - 0x400000, 4), 0);
                    byte[] objectHeader = Read(process, model, 16);
                    if (BitConverter.ToInt32(objectHeader, 0) != count ||
                        BitConverter.ToUInt32(objectHeader, 12) != address)
                        throw new InvalidDataException("Source model identity differs for " + names[mesh]);
                    byte[] vertices = Read(process, BitConverter.ToUInt32(objectHeader, 4), count * 32);
                    for (int vertex = 0; vertex < count; vertex++) {
                        int source = vertex * 32;
                        writer.Write(vertices, source, 12);
                        writer.Write(vertices, source + 24, 8);
                        float nx = BitConverter.ToSingle(vertices, source + 12);
                        float ny = BitConverter.ToSingle(vertices, source + 16);
                        float nz = BitConverter.ToSingle(vertices, source + 20);
                        writer.Write(0.2f + Math.Max(0.0f, -nx * 0.4f + ny * 0.5656854f - nz * 0.4f));
                        writer.Write(vertices, source + 12, 12);
                    }
                } else {
                    byte[] vertices = Read(process, address + 4, count * 24);
                    byte[] noNormal = new byte[12];
                    for (int vertex = 0; vertex < count; vertex++) {
                        writer.Write(vertices, vertex * 24, 24);
                        writer.Write(noNormal);
                    }
                }
                long location = address + 4 + count * 24;
                int faces = 0;
                while (true) {
                    if (faces > 4096)
                        throw new InvalidDataException("Too many faces in " + names[mesh]);
                    int degree = BitConverter.ToInt32(Read(process, location, 4), 0);
                    writer.Write(degree);
                    if (degree == 0)
                        break;
                    if (degree < 3 || degree > 64)
                        throw new InvalidDataException("Invalid polygon in " + names[mesh]);
                    byte[] indices = Read(process, location + 4, degree * 4);
                    for (int j = 0; j < degree; j++) {
                        uint index = BitConverter.ToUInt32(indices, j * 4);
                        if (index % 44 != 0 || index / 44 >= count)
                            throw new InvalidDataException("Invalid vertex offset in " + names[mesh]);
                    }
                    writer.Write(indices);
                    location += 4 + degree * 4;
                    faces++;
                }
                Console.WriteLine("{0}: {1} vertices, {2} faces", names[mesh], count, faces);
            }
            File.WriteAllBytes(file, buffer.ToArray());
        }
    }
}
'@

$game = Start-Process -FilePath $reference -WorkingDirectory $Folder -WindowStyle Hidden -PassThru
try {
    $start = [IntPtr]::Zero
    for ($i = 0; $i -lt 100 -and $start -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 100
        $game.Refresh()
        if ($game.HasExited) { throw 'AirXonix exited before the setup dialog opened.' }
        $start = [AirXonixMeshCapture]::GetDlgItem($game.MainWindowHandle, 1007)
    }
    if ($start -eq [IntPtr]::Zero) { throw 'The Windows game setup button did not appear.' }
    if (![AirXonixMeshCapture]::PostMessage($start, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)) {
        throw 'Could not start the Windows game.'
    }
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 250
        if ($game.HasExited) { throw 'AirXonix exited before the 3D meshes loaded.' }
        try {
            [AirXonixMeshCapture]::Write($game.Handle, $game.MainModule.BaseAddress.ToInt64(), $OutputPath)
            break
        }
        catch {
            if ($i -eq 39) { throw }
        }
    }
}
finally {
    if (!$game.HasExited -and (!$game.CloseMainWindow() -or !$game.WaitForExit(2000))) {
        Stop-Process -Id $game.Id
        $game.WaitForExit()
    }
    $game.Dispose()
}
