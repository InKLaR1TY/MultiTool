param(
    [string]$Bin = (Join-Path $PSScriptRoot '..\build\Release\bin'),
    [int]$Runs = 20,
    [int]$MemoryLimitKb = 5120,
    [int]$OpenLimitMs = 150
)
$ErrorActionPreference = 'Stop'
$slowSource = @'
using System;
using System.ComponentModel;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class SlowTarget {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct Startup {
        public int Size; public string Reserved, Desktop, Title; public int X, Y, Width, Height, Columns, Rows, Fill, Flags;
        public short Show, ReservedSize; public IntPtr ReservedData, Input, Output, Error;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct Created { public IntPtr Process, Thread; public int ProcessId, ThreadId; }
    [StructLayout(LayoutKind.Sequential)]
    struct Message { public IntPtr Window; public uint Id; public IntPtr W, L; public uint Time; public int X, Y; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr mode, int flags, uint access, IntPtr security);
    [DllImport("user32.dll", SetLastError = true)] static extern bool SetThreadDesktop(IntPtr desktop);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateWindowExW(int extended, string type, string title, uint style, int x, int y, int width, int height,
        IntPtr parent, IntPtr menu, IntPtr instance, IntPtr data);
    [DllImport("user32.dll")] static extern IntPtr SetFocus(IntPtr window);
    [DllImport("user32.dll")] static extern bool PeekMessageW(out Message message, IntPtr window, uint first, uint last, uint remove);
    [DllImport("user32.dll")] static extern IntPtr DispatchMessageW(ref Message message);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateProcessW(string application, StringBuilder command, IntPtr process, IntPtr thread, bool inherit, uint flags,
        IntPtr environment, string folder, ref Startup startup, out Created created);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);

    static string desktopName;
    static IntPtr window;
    static Exception failure;

    static long Start(int delay) {
        desktopName = "MultiToolPerf" + Guid.NewGuid().ToString("N");
        var ready = new ManualResetEvent(false);
        var thread = new Thread(() => {
            try {
                var desktop = CreateDesktopW(desktopName, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000, IntPtr.Zero);
                if (desktop == IntPtr.Zero || !SetThreadDesktop(desktop)) throw new Win32Exception();
                window = CreateWindowExW(0, "EDIT", "slow", 0x10CF0000, 100, 100, 400, 300, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
                if (window == IntPtr.Zero) throw new Win32Exception();
                SetFocus(window);
            } catch (Exception error) { failure = error; }
            ready.Set();
            if (failure != null) return;
            while (true) {
                Message message;
                while (PeekMessageW(out message, IntPtr.Zero, 0, 0, 1)) DispatchMessageW(ref message);
                Thread.Sleep(delay);
            }
        });
        thread.IsBackground = true;
        thread.Start();
        ready.WaitOne();
        if (failure != null) throw failure;
        return window.ToInt64();
    }

    static void Main(string[] options) {
        Console.WriteLine(Start(int.Parse(options[0])));
        string line;
        while ((line = Console.ReadLine()) != null) Console.WriteLine(Run(options[1], line).Trim());
        Environment.Exit(0);
    }

    static string Run(string application, string arguments) {
        using (var pipe = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable)) {
            var output = pipe.ClientSafePipeHandle.DangerousGetHandle();
            var startup = new Startup { Desktop = desktopName, Flags = 0x100, Output = output, Error = output };
            startup.Size = Marshal.SizeOf(startup);
            Created created;
            if (!CreateProcessW(application, new StringBuilder("\"" + application + "\" " + arguments), IntPtr.Zero, IntPtr.Zero, true, 0,
                IntPtr.Zero, null, ref startup, out created)) throw new Win32Exception();
            pipe.DisposeLocalCopyOfClientHandle();
            CloseHandle(created.Process);
            CloseHandle(created.Thread);
            using (var reader = new StreamReader(pipe)) return reader.ReadToEnd();
        }
    }
}
'@
$Bin = (Resolve-Path $Bin).Path
$data = Join-Path ([IO.Path]::GetTempPath()) ('multitool-perf-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $data | Out-Null
$previous = $env:MULTITOOL_DATA_DIR
$env:MULTITOOL_DATA_DIR = $data
$failed = $false
try {
    $memory = & (Join-Path $Bin 'mt-core.exe') --self-test-memory | Out-String
    $memory = [regex]::Match($memory, '\d{5,}').Value
    if (-not $memory) { throw 'mt-core did not report its memory.' }
    $kb = [math]::Round([double]$memory / 1024)
    if ($kb -gt $MemoryLimitKb) { $failed = $true }
    '{0,-8} idle private working set {1} KB, limit {2} KB' -f 'core', $kb, $MemoryLimitKb

    $palette = Join-Path $Bin 'mt-palette.exe'
    $helper = Join-Path $data 'slow-target.exe'
    Add-Type -TypeDefinition $slowSource -OutputAssembly $helper -OutputType ConsoleApplication
    $info = New-Object Diagnostics.ProcessStartInfo $helper, "1500 `"$palette`""
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $info.RedirectStandardOutput = $true
    $slow = [Diagnostics.Process]::Start($info)
    $window = $slow.StandardOutput.ReadLine()
    if (-not $window) { throw 'The slow target did not start.' }
    $cases = foreach ($target in 'none', 'slow') { foreach ($style in 'radial', 'list', 'grid') { @{ Style = $style; Slow = $target -eq 'slow' } } }
    foreach ($case in $cases) {
        $style = $case.Style
        $pending = 0
        $times = foreach ($run in 1..$Runs) {
            $arguments = "--style $style --trigger click --x 600 --y 500 --measure"
            if ($case.Slow) {
                $slow.StandardInput.WriteLine("$arguments --window $window")
                $output = $slow.StandardOutput.ReadLine()
            }
            else { $output = & $palette $arguments.Split(' ') | Out-String }
            $value = [regex]::Match($output, '\d+(\.\d+)?').Value
            if (-not $value) { throw "mt-palette did not report a time for $style." }
            if ($output -match 'context=pending') { $pending++ }
            [double]::Parse($value, [Globalization.CultureInfo]::InvariantCulture)
        }
        $sorted = @($times | Sort-Object)
        $median = $sorted[[math]::Floor(($sorted.Count - 1) / 2)]
        $p95 = $sorted[[math]::Ceiling($sorted.Count * 0.95) - 1]
        if ($p95 -gt $OpenLimitMs) { $failed = $true }
        $note = ''
        if ($case.Slow) {
            $note = ", slow target, context still loading in $pending of $Runs"
            if ($pending -lt $Runs / 2) { throw 'The slow target answered too fast, the case proves nothing.' }
        }
        '{0,-8} first frame median {1:0} ms, p95 {2:0} ms, limit {3} ms{4}' -f $style, $median, $p95, $OpenLimitMs, $note
    }
}
finally {
    if ($slow -and -not $slow.HasExited) {
        $slow.StandardInput.Close()
        if (-not $slow.WaitForExit(5000)) { $slow.Kill(); $slow.WaitForExit() }
    }
    $env:MULTITOOL_DATA_DIR = $previous
    Remove-Item -Recurse -Force $data
}
if ($failed) { exit 1 }
