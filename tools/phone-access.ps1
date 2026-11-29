# Windows side of "open the TrueDraw console on a phone" (run ELEVATED; tools/phone_view.sh does this via a UAC prompt).
#
# WSL2 (NAT mode) is not reachable from the local network. This forwards ONE TCP port from the Windows Wi-Fi address
# to the READ-ONLY bridge inside WSL2 (tools/bridge.py --readonly), and opens ONE firewall rule for that port, limited
# to the local subnet. Nothing else is exposed. The command-capable bridge (port 8080) listens on loopback only and is
# never forwarded.
#
#   -ListenAddress   Windows Wi-Fi IPv4 address (what the phone connects to)
#   -ConnectAddress  the WSL2 address the read-only bridge listens on
#   -Port            default 8081
#   -Remove          delete the forward and the firewall rule again
param(
    [Parameter(Mandatory = $true)][string]$ListenAddress,
    [string]$ConnectAddress,
    [int]$Port = 8081,
    [switch]$Remove,
    [string]$Log = "C:\Users\Public\truedraw-phone-access.log"
)
$ErrorActionPreference = "Stop"
$rule = "TrueDraw read-only console ($Port)"
function Say($m) { $l = "$(Get-Date -Format s) $m"; $l | Out-File -FilePath $Log -Append -Encoding ascii; $l }
try {
    if ($ListenAddress -notmatch '^\d{1,3}(\.\d{1,3}){3}$') { throw "bad ListenAddress" }
    if ($ListenAddress -match '^(127\.|169\.254\.|0\.)') { throw "ListenAddress must be the LAN address, not loopback/link-local" }
    if ($Remove) {
        netsh interface portproxy delete v4tov4 listenaddress=$ListenAddress listenport=$Port | Out-Null
        Get-NetFirewallRule -DisplayName $rule -ErrorAction SilentlyContinue | Remove-NetFirewallRule
        Say "REMOVED forward $ListenAddress`:$Port and firewall rule '$rule'"
        return
    }
    if ($ConnectAddress -notmatch '^\d{1,3}(\.\d{1,3}){3}$') { throw "bad ConnectAddress" }
    $svc = Get-Service iphlpsvc
    if ($svc.Status -ne "Running") { Start-Service iphlpsvc }
    netsh interface portproxy delete v4tov4 listenaddress=$ListenAddress listenport=$Port 2>$null | Out-Null
    netsh interface portproxy add v4tov4 listenaddress=$ListenAddress listenport=$Port connectaddress=$ConnectAddress connectport=$Port | Out-Null
    Get-NetFirewallRule -DisplayName $rule -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    New-NetFirewallRule -DisplayName $rule -Direction Inbound -Action Allow -Protocol TCP -LocalPort $Port `
        -LocalAddress $ListenAddress -RemoteAddress LocalSubnet -Profile Any | Out-Null
    Say "OK forward $ListenAddress`:$Port -> $ConnectAddress`:$Port; firewall rule '$rule' (inbound TCP $Port, local subnet only)"
} catch {
    Say "ERROR $($_.Exception.Message)"
    exit 1
}
