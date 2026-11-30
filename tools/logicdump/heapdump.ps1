# Dumps the game's logic interpreter for offline analysis: the m1logic4.dll image plus every chunk of
# private read-write memory that holds Python objects. A chunk counts as Python memory when it contains
# a pointer to one of the interpreter's static type objects (type, str, int, dict, tuple, list, code,
# float, bytes: the last one matters, a long function's bytecode can sit alone in a chunk), whose RVAs are passed in; -All keeps every chunk instead.
#
# Take the dump inside a run: the logic imports most modules when a run starts (a lobby dump held
# 22k functions, a run dump 33k). The default RVAs are from the game build of 2026-11; when the
# script reports that no chunk matched, they have moved: run once with -All, then read the new ones
# from the type objects (heapcode.py prints nothing useful until its own RVA table matches too).
#
# Output in $OutDir:
#   heap.bin      the kept chunks, back to back
#   regions.txt   one line per chunk: <address hex> <size hex> <offset in heap.bin hex>
#   m1logic4.dll.mem and module.txt (base and size of the image)
param(
    [string]$ProcessName = "Gunfire Reborn",
    [string]$OutDir = (Join-Path $env:USERPROFILE "gfr-dump\heap"),
    [string[]]$TypeRvas = @("d7b750", "d6b840", "d72ef0", "d74890", "d73ec0", "d7bdf0", "d81ac0", "d78240", "d77ef0"),
    [switch]$All
)
$src = @"
using System; using System.Collections.Generic; using System.IO; using System.Runtime.InteropServices;
public static class HeapDump {
    [StructLayout(LayoutKind.Sequential)] struct MBI {
        public IntPtr BaseAddress, AllocationBase; public uint AllocationProtect; public IntPtr RegionSize;
        public uint State, Protect, Type; }
    [DllImport("kernel32.dll")] static extern IntPtr OpenProcess(uint a, bool i, int pid);
    [DllImport("kernel32.dll")] static extern bool ReadProcessMemory(IntPtr h, IntPtr addr, byte[] buf, IntPtr size, out IntPtr read);
    [DllImport("kernel32.dll")] static extern IntPtr VirtualQueryEx(IntPtr h, IntPtr addr, out MBI info, IntPtr len);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    const int Chunk = 1 << 20;

    public static void Module(int pid, long addr, long size, string path) {
        IntPtr h = OpenProcess(0x0410, false, pid);
        using (var f = File.Create(path)) {
            var buf = new byte[0x1000]; IntPtr got;
            for (long o = 0; o < size; o += 0x1000) {
                Array.Clear(buf, 0, buf.Length);
                ReadProcessMemory(h, new IntPtr(addr + o), buf, new IntPtr(0x1000), out got);
                f.Write(buf, 0, 0x1000);
            }
        }
        CloseHandle(h);
    }

    static bool HoldsSeed(byte[] buf, int length, HashSet<long> seeds, long low, long high) {
        for (int i = 0; i + 8 <= length; i += 8) {
            long w = BitConverter.ToInt64(buf, i);
            if (w >= low && w <= high && seeds.Contains(w)) return true;
        }
        return false;
    }

    // Returns "<chunks kept> <bytes kept> <bytes scanned>".
    public static string Heap(int pid, long[] seedList, bool all, string heapPath, string indexPath) {
        var seeds = new HashSet<long>(seedList);
        long low = long.MaxValue, high = long.MinValue;
        foreach (long s in seedList) { if (s < low) low = s; if (s > high) high = s; }
        IntPtr h = OpenProcess(0x0410, false, pid);
        long kept = 0, keptBytes = 0, scanned = 0, offset = 0;
        var buf = new byte[Chunk];
        using (var heap = File.Create(heapPath))
        using (var index = new StreamWriter(indexPath)) {
            long at = 0x10000;
            MBI info;
            while (VirtualQueryEx(h, new IntPtr(at), out info, new IntPtr(Marshal.SizeOf(typeof(MBI)))) != IntPtr.Zero) {
                long start = info.BaseAddress.ToInt64(), size = info.RegionSize.ToInt64();
                // committed, private, PAGE_READWRITE (modifier bits such as PAGE_GUARD ignored)
                if (info.State == 0x1000 && info.Type == 0x20000 && (info.Protect & 0xFF) == 0x04) {
                    for (long o = 0; o < size; o += Chunk) {
                        int want = (int)Math.Min(Chunk, size - o); IntPtr got;
                        int have;
                        if (ReadProcessMemory(h, new IntPtr(start + o), buf, new IntPtr(want), out got)) have = (int)got.ToInt64();
                        else {
                            // One unreadable page fails the whole read: take the chunk page by page and
                            // leave zeros where a page cannot be read.
                            Array.Clear(buf, 0, want); have = 0;
                            var page = new byte[0x1000];
                            for (int p = 0; p < want; p += 0x1000) {
                                int n = Math.Min(0x1000, want - p);
                                if (ReadProcessMemory(h, new IntPtr(start + o + p), page, new IntPtr(n), out got)) { Array.Copy(page, 0, buf, p, n); have = p + n; }
                            }
                            if (have == 0) continue;
                            have = want;
                        }
                        scanned += have;
                        if (have < 8 || !(all || HoldsSeed(buf, have, seeds, low, high))) continue;
                        heap.Write(buf, 0, have);
                        index.WriteLine("{0:x} {1:x} {2:x}", start + o, have, offset);
                        offset += have; kept++; keptBytes += have;
                    }
                }
                long next = start + size;
                if (next <= at) break;
                at = next;
            }
        }
        CloseHandle(h);
        return kept + " " + keptBytes + " " + scanned;
    }
}
"@
Add-Type -TypeDefinition $src
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$proc = Get-Process -Name $ProcessName -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { Write-Output "not running"; exit 1 }
$logic = $proc.Modules | Where-Object { $_.ModuleName -ieq "m1logic4.dll" } | Select-Object -First 1
if (-not $logic) { Write-Output "m1logic4.dll not loaded"; exit 1 }
$base = $logic.BaseAddress.ToInt64()
[HeapDump]::Module($proc.Id, $base, $logic.ModuleMemorySize, (Join-Path $OutDir "m1logic4.dll.mem"))
Set-Content -Path (Join-Path $OutDir "module.txt") -Value ("{0:x} {1:x}" -f $base, $logic.ModuleMemorySize)
$seeds = [long[]]($TypeRvas | ForEach-Object { $base + [Convert]::ToInt64($_, 16) })
$result = [HeapDump]::Heap($proc.Id, $seeds, [bool]$All, (Join-Path $OutDir "heap.bin"), (Join-Path $OutDir "regions.txt"))
$parts = $result.Split(' ')
Write-Output ("m1logic4.dll base 0x{0:x} size 0x{1:x}" -f $base, $logic.ModuleMemorySize)
Write-Output ("kept {0} chunks, {1:N0} MB of {2:N0} MB scanned -> {3}" -f $parts[0], ([long]$parts[1] / 1MB), ([long]$parts[2] / 1MB), $OutDir)
if ([long]$parts[0] -eq 0) { Write-Output "no chunk matched: the type RVAs may be stale (game update). Re-run with -All." }
