# Starts the unpacked Windows package the way a player would, with only Windows' own folders on
# PATH, and expects exit code 3 (the ROM is missing).  Used by .github/workflows/release.yml.
#   pwsh packaging/windows/check-start.ps1 <folder with moonlight-museum-recompiled.exe>
param([string]$Dir = "t")

$env:SDL_VIDEODRIVER = "dummy"; $env:SDL_AUDIODRIVER = "dummy"
$env:PATH = "C:\Windows\System32;C:\Windows"

Add-Type -Namespace W -Name K -MemberDefinition @'
  public delegate bool EnumProc(System.IntPtr h, System.IntPtr l);
  [DllImport("kernel32.dll")] public static extern uint SetErrorMode(uint mode);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, System.IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(System.IntPtr w, EnumProc f, System.IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr h, out uint pid);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(System.IntPtr h, System.Text.StringBuilder s, int n);
  // The text of a process's windows and their controls, e.g. the message in an error box.
  public static System.Collections.Generic.List<string> Texts(uint pid) {
    var all = new System.Collections.Generic.List<string>();
    EnumWindows((h, l) => {
      uint p; GetWindowThreadProcessId(h, out p);
      if (p != pid) return true;
      var b = new System.Text.StringBuilder(4096); GetWindowText(h, b, 4096); all.Add("window: " + b);
      EnumChildWindows(h, (c, m) => {
        var t = new System.Text.StringBuilder(4096); GetWindowText(c, t, 4096);
        if (t.Length > 0) all.Add("  " + t);
        return true; }, System.IntPtr.Zero);
      return true; }, System.IntPtr.Zero);
    return all;
  }
'@
# No loader or crash dialogs that nobody could click: fail with a code instead (inherited).
[W.K]::SetErrorMode(3) | Out-Null

$exe = Join-Path $Dir "moonlight-museum-recompiled.exe"
$p = Start-Process -FilePath $exe -ArgumentList "--game=C:\nonexistent.ws", "--frames", "1" -PassThru
$done = $p.WaitForExit(60000)

$base = Join-Path $env:APPDATA "Moonlight Museum Recompiled"
foreach ($f in "moonlight-museum-recompiled.log", "moonlight-museum-recompiled.out.log") {
    $path = Join-Path $base $f
    if (Test-Path $path) { Write-Host "--- $f"; Get-Content $path | Write-Host }
    else { Write-Host "--- ${f}: not written" }
}
if (-not $done) {
    Write-Host "--- still running after 60 s, its windows:"
    [W.K]::Texts([uint32]$p.Id) | ForEach-Object { Write-Host $_ }
    Stop-Process -Id $p.Id -Force
    throw "the program did not exit"
}
if ($p.ExitCode -ne 3) { throw ("exit code {0} (0x{0:X8}), expected 3" -f $p.ExitCode) }
Write-Host "ok: exit code 3"
