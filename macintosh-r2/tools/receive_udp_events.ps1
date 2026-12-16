param(
    [ValidateRange(1, 65535)]
    [int]$Port = 5005
)

$listener = New-Object System.Net.Sockets.UdpClient -ArgumentList $Port
Write-Host "Listening for UDP event lines on port $Port. Press Ctrl+C to stop."

try {
    while ($true) {
        $remote = New-Object System.Net.IPEndPoint(
            [System.Net.IPAddress]::Any,
            0
        )
        $bytes = $listener.Receive([ref]$remote)
        $line = [System.Text.Encoding]::ASCII.GetString($bytes).TrimEnd("`r", "`n")
        Write-Host ("{0}:{1}  {2}" -f $remote.Address, $remote.Port, $line)
    }
}
finally {
    $listener.Close()
}
