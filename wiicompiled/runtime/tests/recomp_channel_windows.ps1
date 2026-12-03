param([Parameter(Mandatory = $true)][string]$Executable)
$ErrorActionPreference = 'Stop'
$name = 'FrightWorks-test-' + [guid]::NewGuid().ToString('N')
$pipe = [System.IO.Pipes.NamedPipeServerStream]::new($name, [System.IO.Pipes.PipeDirection]::InOut, 1,
    [System.IO.Pipes.PipeTransmissionMode]::Byte, [System.IO.Pipes.PipeOptions]::Asynchronous)
$process = $null
try {
    $start = [System.Diagnostics.ProcessStartInfo]::new($Executable)
    $start.UseShellExecute = $false
    $start.EnvironmentVariables['RL_SESSION'] = $name
    $process = [System.Diagnostics.Process]::Start($start)
    $connection = $pipe.WaitForConnectionAsync()
    if (-not $connection.Wait(10000)) { throw 'The test game did not connect.' }
    $reader = [System.IO.StreamReader]::new($pipe)
    $writer = [System.IO.StreamWriter]::new($pipe)
    $writer.AutoFlush = $true
    $line = $reader.ReadLineAsync()
    if (-not $line.Wait(10000)) { throw 'The test game did not send hello.' }
    $hello = $line.Result | ConvertFrom-Json
    if ($hello.t -ne 'hello' -or $hello.game -ne 'frightworks-no100f' -or $hello.version -ne 'test' -or $hello.memory) {
        throw 'Unexpected hello.'
    }
    $writer.WriteLine('{"t":"quiet"}')
    $messages = @()
    while ($true) {
        $line = $reader.ReadLineAsync()
        if (-not $line.Wait(10000)) { throw 'The test game did not finish sending.' }
        if ($null -eq $line.Result) { break }
        $message = $line.Result | ConvertFrom-Json
        $messages += $message
        if ($message.t -eq 'event' -and $message.name -eq 'Shovel') { break }
    }
    $pipe.Dispose()
    if (-not $process.WaitForExit(10000) -or $process.ExitCode -ne 0) { throw 'The test game failed.' }
    $actual = @($messages | ForEach-Object { if ($_.t -eq 'event') { "event:$($_.name)" } else { $_.t } })
    $expected = @('casual', 'save_loaded', 'event:Map', 'event:boss-black-knight', 'save_loaded', 'save_loaded', 'event:Shovel')
    if (($actual -join ',') -ne ($expected -join ',')) { throw "Unexpected messages: $($actual -join ',')" }
    if ($messages[0].reason -ne 'restored_progress') { throw 'Restored progress was not marked casual.' }
    Write-Output 'RecompLauncher named-pipe test passed.'
}
finally {
    $pipe.Dispose()
    if ($null -ne $process) {
        if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force }
        $process.Dispose()
    }
}
