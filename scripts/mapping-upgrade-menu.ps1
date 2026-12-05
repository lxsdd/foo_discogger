param([Parameter(Mandatory)][int]$HostPid,
      [Parameter(Mandatory)][long]$OwnerHwnd,
      [Parameter(Mandatory)][ValidateSet('Export...','Append from ...')][string]$Label)
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:OS -ne 'Windows_NT') { throw 'Windows runner only' }
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class MappingMenuFence {
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l,t,r,b; }
 [StructLayout(LayoutKind.Sequential)] public struct GUITHREADINFO {
   public int cbSize; public uint flags;
   public IntPtr hwndActive, hwndFocus, hwndCapture, hwndMenuOwner, hwndMoveSize, hwndCaret;
   public RECT rcCaret;
 }
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
 [DllImport("user32.dll")] static extern bool GetGUIThreadInfo(uint id, ref GUITHREADINFO info);
 public static bool OwnsPopup(IntPtr hwnd, uint pid) {
   uint owner; uint thread=GetWindowThreadProcessId(hwnd,out owner);
   if (thread==0 || owner!=pid) return false;
   GUITHREADINFO info=new GUITHREADINFO(); info.cbSize=Marshal.SizeOf(typeof(GUITHREADINFO));
   return GetGUIThreadInfo(thread,ref info) && (info.flags&4)!=0 && info.hwndMenuOwner==hwnd;
 }
}
'@
function Assert-Owner {
    [uint32]$owner = 0
    [uint32]$foreground = 0
    $h = [IntPtr]$OwnerHwnd
    if (-not [MappingMenuFence]::IsWindow($h)) { throw 'Mapping owner no longer exists' }
    $null = [MappingMenuFence]::GetWindowThreadProcessId($h,[ref]$owner)
    $null = [MappingMenuFence]::GetWindowThreadProcessId([MappingMenuFence]::GetForegroundWindow(),[ref]$foreground)
    if ($owner -ne $HostPid -or $foreground -ne $HostPid) { throw 'Foreign foreground or owner' }
}
$AE = [System.Windows.Automation.AutomationElement]
$P = [System.Windows.Automation.PropertyCondition]
$CT = [System.Windows.Automation.ControlType]
$pidFilter = $P::new($AE::ProcessIdProperty,$HostPid)
$conditions = [System.Windows.Automation.Condition[]]@(
    $pidFilter,
    $P::new($AE::NameProperty,$Label),
    $P::new($AE::ControlTypeProperty,$CT::MenuItem))
$filter = [System.Windows.Automation.AndCondition]::new($conditions)
$deadline = [DateTime]::UtcNow.AddSeconds(8)
do {
    Assert-Owner
    if ([MappingMenuFence]::OwnsPopup([IntPtr]$OwnerHwnd,[uint32]$HostPid)) {
        $roots = $AE::RootElement.FindAll([System.Windows.Automation.TreeScope]::Children,$pidFilter)
        $matches = @()
        foreach ($root in $roots) {
            $matches += @($root.FindAll([System.Windows.Automation.TreeScope]::Descendants,$filter))
        }
        if ($matches.Count -gt 1) { throw 'Ambiguous native popup menu item' }
        if ($matches.Count -eq 1) {
            $item = $matches[0]
            if (-not $item.Current.IsEnabled -or $item.Current.IsOffscreen -or $item.Current.ProcessId -ne $HostPid) { throw 'Unavailable or foreign menu item' }
            $pattern = $null
            if (-not $item.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern,[ref]$pattern)) { throw 'Native menu item has no InvokePattern' }
            Assert-Owner
            if (-not [MappingMenuFence]::OwnsPopup([IntPtr]$OwnerHwnd,[uint32]$HostPid)) { throw 'Popup owner changed' }
            ([System.Windows.Automation.InvokePattern]$pattern).Invoke()
            exit 0
        }
    }
    Start-Sleep -Milliseconds 100
} while ([DateTime]::UtcNow -lt $deadline)
throw 'Original popup menu item not found'
