param(
    [string] $Xenia = 'D:\Games\xenia_canary_netplay_windows\xenia_canary_netplay.exe',
    [ValidateSet('d3d12', 'vulkan')]
    [string] $Gpu = 'd3d12',
    [switch] $Game,
    [switch] $Performance
)

$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build'
$runName = 'xenia-' + [Guid]::NewGuid().ToString('N')
$run = (New-Item -ItemType Directory -Path (Join-Path $build $runName)).FullName
$emulator = Join-Path $run 'xenia_canary_netplay.exe'
Copy-Item -LiteralPath $Xenia -Destination $emulator
$config = Join-Path $run 'xenia.config.toml'
New-Item -ItemType File -Path $config | Out-Null

function Invoke-AirXonix ([string] $Xex, [string] $Log, [string] $Completed, [string[]] $Expected) {
    $launchArgs = @(
        ('"{0}"' -f $Xex)
        ('--config="{0}"' -f $config)
        ('--storage_root="{0}"' -f $run)
        ('--log_file="{0}"' -f $Log)
        "--gpu=$Gpu"
        $(if ($Performance) { '--readback_resolve=none' } else {
            '--readback_resolve=full'
            '--async_shader_compilation=false'
        })
        '--flush_log=true'
        '--log_level=3'
        '--headless=true'
        '--hid=winkey'
        '--keyboard_mode=1'
        '--keyboard_user_index=0'
        '--keybind_right_thumb=0x78'
        '--discord=false'
        '--auto_check_updates=false'
        '--network_mode=0'
    )
    $process = Start-Process -FilePath $emulator -ArgumentList $launchArgs `
        -WorkingDirectory $run -WindowStyle Hidden -PassThru

    try {
        $finished = $false
        $failed = $false
        for ($iteration = 0; $iteration -lt 50; $iteration++) {
            Start-Sleep -Milliseconds 500
            if (Test-Path -LiteralPath $Log) {
                $finished = Select-String -LiteralPath $Log -SimpleMatch -Quiet -Pattern $Completed
                $failed = Select-String -LiteralPath $Log -SimpleMatch -Quiet -Pattern 'AirXonix: port test failed'
                if ($finished -or $failed) { break }
            }
            if ($process.HasExited) { break }
        }

        if (Test-Path -LiteralPath $Log) {
            Select-String -LiteralPath $Log -SimpleMatch 'AirXonix:' | ForEach-Object { $_.Line }
        }
        if (!$finished -or $failed) {
            if (Test-Path -LiteralPath $Log) { Get-Content -LiteralPath $Log -Tail 20 }
            throw "The Xbox 360 guest did not complete the test. See $Log"
        }
        foreach ($marker in $Expected) {
            if (!(Select-String -LiteralPath $Log -SimpleMatch -Quiet -Pattern $marker)) {
                throw "Missing guest marker '$marker'. See $Log"
            }
        }
        Write-Output "AirXonix test passed. Log at $Log"
    }
    finally {
        if (!$process.HasExited) {
            if (!$process.CloseMainWindow() -or !$process.WaitForExit(3000)) {
                Stop-Process -Id $process.Id
            }
        }
        $process.Dispose()
    }
}

if ($Game -or $Performance) {
    $gameRoot = (New-Item -ItemType Directory -Path (Join-Path $run 'game')).FullName
    $gameAssets = (New-Item -ItemType Directory -Path (Join-Path $gameRoot 'assets')).FullName
    $gameXex = Join-Path $gameRoot 'airxonix.xex'
    Copy-Item -LiteralPath (Join-Path $build 'airxonix.xex') -Destination $gameXex
    Copy-Item -LiteralPath (Join-Path $build 'assets\music') -Destination $gameAssets -Recurse
    Copy-Item -LiteralPath (Join-Path $build 'assets\art') -Destination $gameAssets -Recurse
    Copy-Item -LiteralPath (Join-Path $build 'assets\data') -Destination $gameAssets -Recurse
    $testMarker = Join-Path $gameRoot 'port-test.txt'
    if ($Performance) {
        Set-Content -LiteralPath $testMarker -Value '3' -Encoding Ascii
        Invoke-AirXonix $gameXex (Join-Path $run 'performance.log') 'AirXonix: port test passed' @(
            'native 1920x1080 render target, 2 samples'
            '600 paced 1080p gameplay frames'
        )
        return
    }
    Set-Content -LiteralPath $testMarker -Value '1' -Encoding Ascii
    Invoke-AirXonix $gameXex (Join-Path $run 'play.log') 'AirXonix: port test passed' @(
        'native 1920x1080 render target, 2 samples'
        'loaded 35 upscaled menu and HUD bitmaps'
        'initialized 82 shipped levels in 5 modes'
        'verified powerup timer ranges, drop, pickup bounds, shatter and two spin rates'
        'main, mode selection and gameplay frames submitted'
        'loaded 31 original meshes'
        'options, controls, high scores and game rules frames submitted'
        'verified default Soft effects filter and manual bypass'
        'verified separate ball spawn positions across 82 levels'
        'verified original mine heights, landing order and alternating entry directions'
        'verified original in-game menu geometry, entry hold and resume animation'
        'verified flight, pause, capture, timeout and life loss'
        'verified burned-trail death and directional knockback'
        'wrote save slot 4 through the save menu'
        'verified timeout tumble, original particles, impact sound and respawn timing'
        'verified collision spray, original game-over mesh and input hold'
        'verified campaign completion orbit, input hold and exit fade'
        'verified menu, level, manual change and ending soundtrack transitions'
        'advanced a level and accepted a high-score name'
        'audio frames from original music and sound'
        'verified FPS display, timing and toggle'
    )
    Add-Type -AssemblyName System.Drawing
    foreach ($name in 'ui-title.bmp', 'lighting-gameplay.bmp') {
        $capture = Get-ChildItem -LiteralPath (Join-Path $run 'content') -Filter $name -Recurse |
            Select-Object -First 1
        if (!$capture) { throw "Missing native capture $name" }
        $frame = [System.Drawing.Bitmap]::new($capture.FullName)
        try {
            if ($frame.Width -ne 1920 -or $frame.Height -ne 1080) {
                throw "Unexpected capture dimensions in $($capture.FullName)"
            }
            $heart = $frame.GetPixel(37, 31)
            if ($name -eq 'lighting-gameplay.bmp' -and ($heart.R -lt 150 -or $heart.G -gt 100 -or $heart.B -gt 100)) {
                throw "Missing red HUD heart in $($capture.FullName)"
            }
            if ($name -eq 'ui-title.bmp' -and $frame.GetPixel(960, 225).B -lt 150) {
                throw "Missing upper title artwork in $($capture.FullName)"
            }
        } finally {
            $frame.Dispose()
        }
    }
    Set-Content -LiteralPath $testMarker -Value '2' -Encoding Ascii
    Invoke-AirXonix $gameXex (Join-Path $run 'reload.log') 'AirXonix: port test passed' @(
        'reopened save slot 4 from a new emulator launch'
        'loaded checkpoint starts with level soundtrack'
        'settings and named high score persisted across launches'
        'explicit effects filter bypass persisted across launches'
    )
} else {
    $titleXex = (Get-Item -LiteralPath (Join-Path $build 'airxonix-title.xex')).FullName
    Invoke-AirXonix $titleXex (Join-Path $run 'xenia.log') 'AirXonix: original title frame submitted' @(
        'indexed 73 original bitmaps'
        'decoded original title bitmap (345x203)'
    )
}
