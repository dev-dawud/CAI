<#
.SYNOPSIS
    Suite-aware launcher for CAI vs. C++20 on Google AI Studio (OpenAI-compatible endpoint).

.DESCRIPTION
    Loads GEMINI_API_KEY from the gitignored .env.local file (never echoes or logs the key),
    optionally auto-discovers the best matching gemini-3.5-flash-lite model ID via
    /v1beta/openai/models, runs a single-task smoke test (unless -SkipSmokeTest or -Resume is set),
    and executes the selected benchmark resuming from the smoke test without wasting quota.

.EXAMPLE
    .\benchmarks\run_gemini_benchmark.ps1 -ListModelsOnly
    Lists available text models (highlighting flash-lite and gemma-4 IDs) without spending generation quota.

.EXAMPLE
    .\benchmarks\run_gemini_benchmark.ps1
    Runs E01 smoke test followed by the selected benchmark with auto-discovered flash-lite model.

.EXAMPLE
    .\benchmarks\run_gemini_benchmark.ps1 -Model "gemma-4-31b-it" -Output "build\benchmark_reports\gemma.md"
    Targets a specific model and writes results to a separate Markdown/JSON pair.
#>

[CmdletBinding()]
param(
    [string]$Model = "",
    [double]$RequestDelay = 5.0,
    [int]$MaxTokens = 4096,
    [ValidateSet("default", "none", "low", "medium", "high")]
    [string]$ReasoningEffort = "default",
    [ValidateSet("v03", "v04", "v05", "all")]
    [string]$Suite = "v03",
    [string]$Output = "",
    [switch]$SkipSmokeTest,
    [switch]$Resume,
    [switch]$ListModelsOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Ensure TLS 1.2 is enabled on Windows PowerShell 5.1
try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
} catch {
    # Ignore if runtime manages TLS automatically (PowerShell 7+)
}

$BaseUrl = "https://generativelanguage.googleapis.com/v1beta/openai/"
$PlaceholderKey = "PASTE_YOUR_AI_STUDIO_KEY_HERE"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$EnvLocalPath = Join-Path $RepoRoot ".env.local"
$Suite = $Suite.ToLowerInvariant()
$SmokeTask = if ($Suite -eq "v05") { "E21" } elseif ($Suite -eq "v04") { "E11" } else { "E01" }
if (-not $Output -and -not $ListModelsOnly) {
    $Folder = Join-Path $RepoRoot "build\benchmark_reports\$Suite\gemini"
    if ($Resume) {
        $LastRun = Get-ChildItem -LiteralPath $Folder -Filter "run-*.json" -File |
            Sort-Object Name -Descending | Select-Object -First 1
        if (-not $LastRun) { throw "No $Suite Gemini report to resume." }
        $Output = [IO.Path]::ChangeExtension($LastRun.FullName, ".md")
    } else {
        $Output = Join-Path $Folder ("run-" + [DateTime]::UtcNow.ToString("yyyyMMddTHHmmssfffffff") + ".md")
    }
}

function Read-GeminiApiKeyFromEnvFile {
    param([string]$FilePath)

    if (-not (Test-Path -LiteralPath $FilePath -PathType Leaf)) {
        return ""
    }

    foreach ($rawLine in (Get-Content -LiteralPath $FilePath -Encoding UTF8)) {
        $line = $rawLine.Trim()
        if ([string]::IsNullOrWhiteSpace($line) -or $line.StartsWith("#")) {
            continue
        }
        if ($line -match '^\s*GEMINI_API_KEY\s*=\s*(.*)\s*$') {
            $val = $Matches[1].Trim()
            if (($val.StartsWith('"') -and $val.EndsWith('"')) -or ($val.StartsWith("'") -and $val.EndsWith("'"))) {
                if ($val.Length -ge 2) {
                    $val = $val.Substring(1, $val.Length - 2).Trim()
                }
            }
            return $val
        }
    }
    return ""
}

function Get-AiStudioTextModels {
    param(
        [string]$EndpointBaseUrl,
        [string]$ApiKey
    )

    $modelsUrl = $EndpointBaseUrl.TrimEnd("/") + "/models"
    $headers = @{
        "Authorization" = "Bearer $ApiKey"
    }

    try {
        $resp = Invoke-RestMethod -Uri $modelsUrl -Method Get -Headers $headers -TimeoutSec 30
    } catch {
        $statusInfo = ""
        if ($_.Exception.Response -and $_.Exception.Response.StatusCode) {
            $statusInfo = " (HTTP $([int]$_.Exception.Response.StatusCode))"
        }
        throw "Failed to query $modelsUrl$statusInfo. Verify your GEMINI_API_KEY in .env.local and network connectivity."
    }

    $rawIds = @()
    if ($resp -and $resp.data) {
        foreach ($entry in @($resp.data)) {
            if ($entry -and $entry.id) {
                $cleanId = ([string]$entry.id) -replace '^models/', ''
                if (-not [string]::IsNullOrWhiteSpace($cleanId)) {
                    $rawIds += $cleanId
                }
            }
        }
    }

    # Filter out non-text / embedding / media-only models
    $excludePattern = '(embed|imagen|veo|tts|audio|lyria|aqa|bisociate|robotics|computer-use)'
    $textIds = @($rawIds | Where-Object { $_ -notmatch $excludePattern } | Sort-Object -Unique)
    return $textIds
}

function Select-BestFlashLiteModel {
    param([string[]]$TextModels)

    if (-not $TextModels -or $TextModels.Count -eq 0) {
        return ""
    }

    # 1. Exact match for gemini-3.5-flash-lite
    $exact = @($TextModels | Where-Object { $_ -ieq "gemini-3.5-flash-lite" })
    if ($exact.Count -gt 0) { return $exact[0] }

    # 2. Any gemini-3.5-flash-lite* variant (prefer shortest/canonical or latest)
    $v35 = @($TextModels | Where-Object { $_ -imatch '^gemini-3\.5-flash-lite' } | Sort-Object Length, { $_ })
    if ($v35.Count -gt 0) { return $v35[0] }

    # 3. Any gemini-3*-flash-lite variant
    $v3x = @($TextModels | Where-Object { $_ -imatch '^gemini-3(\.\d+)?-flash-lite' } | Sort-Object -Descending)
    if ($v3x.Count -gt 0) { return $v3x[0] }

    # 4. Any flash-lite fallback (prefer highest version, non-preview if exact exists)
    $anyLite = @($TextModels | Where-Object { $_ -imatch 'flash-lite' } | Sort-Object -Descending)
    if ($anyLite.Count -gt 0) { return $anyLite[0] }

    return ""
}

# --- 1. Resolve and validate GEMINI_API_KEY (never echo or log it) ---
$priorEnvKey = $env:GEMINI_API_KEY
$keySource = ""
$resolvedKey = ""

if (-not [string]::IsNullOrWhiteSpace($priorEnvKey) -and $priorEnvKey.Trim() -ne $PlaceholderKey) {
    $resolvedKey = $priorEnvKey.Trim()
    $keySource = "environment variable"
} else {
    $fileKey = Read-GeminiApiKeyFromEnvFile -FilePath $EnvLocalPath
    if (-not [string]::IsNullOrWhiteSpace($fileKey) -and $fileKey -ne $PlaceholderKey) {
        $resolvedKey = $fileKey
        $keySource = ".env.local"
    }
}

if ([string]::IsNullOrWhiteSpace($resolvedKey)) {
    Write-Error (
        "GEMINI_API_KEY is not configured. Open '$EnvLocalPath' and replace " +
        "'$PlaceholderKey' with your Google AI Studio API key (or set `$env:GEMINI_API_KEY)."
    )
    exit 1
}

Write-Host "Loaded GEMINI_API_KEY from $keySource (value hidden)." -ForegroundColor Cyan

try {
    # Export only for child processes during this script invocation
    $env:GEMINI_API_KEY = $resolvedKey

    # --- 2. Model listing / auto-discovery ---
    $needModelQuery = $ListModelsOnly -or [string]::IsNullOrWhiteSpace($Model)
    if ($needModelQuery) {
        Write-Host "Querying available models from Google AI Studio (/v1beta/openai/models)..." -ForegroundColor Cyan
        $textModels = @(Get-AiStudioTextModels -EndpointBaseUrl $BaseUrl -ApiKey $resolvedKey)

        if ($textModels.Count -eq 0) {
            Write-Error "No text models were returned by $BaseUrl/models."
            exit 1
        }

        $flashLiteModels = @($textModels | Where-Object { $_ -imatch 'flash-lite' })
        $gemma4Models = @($textModels | Where-Object { $_ -imatch 'gemma-4' })

        Write-Host ""
        Write-Host "Matching flash-lite models ($($flashLiteModels.Count)):" -ForegroundColor Green
        if ($flashLiteModels.Count -gt 0) {
            foreach ($m in $flashLiteModels) { Write-Host "  - $m" }
        } else {
            Write-Host "  (none found)"
        }

        Write-Host "Matching gemma-4 models ($($gemma4Models.Count)):" -ForegroundColor Green
        if ($gemma4Models.Count -gt 0) {
            foreach ($m in $gemma4Models) { Write-Host "  - $m" }
        } else {
            Write-Host "  (none found)"
        }

        if ($ListModelsOnly) {
            Write-Host ""
            Write-Host "All available text models ($($textModels.Count)):" -ForegroundColor Cyan
            foreach ($m in $textModels) { Write-Host "  - $m" }
            Write-Host ""
            Write-Host "Listed models without spending generation quota. Exiting." -ForegroundColor Cyan
            exit 0
        }

        $Model = Select-BestFlashLiteModel -TextModels $textModels
        if ([string]::IsNullOrWhiteSpace($Model)) {
            Write-Host ""
            Write-Host "Available text models:" -ForegroundColor Yellow
            foreach ($m in $textModels) { Write-Host "  - $m" }
            Write-Error "Could not auto-detect a flash-lite model. Re-run with -Model <model-id>."
            exit 1
        }
        Write-Host ""
        Write-Host "Auto-selected model: $Model" -ForegroundColor Green
    } else {
        $Model = $Model.Trim() -replace '^models/', ''
        Write-Host "Using explicit model: $Model" -ForegroundColor Green
    }

    # --- 3. Preflight checks for local toolchain & Python venv ---
    $PythonExe = Join-Path $RepoRoot "benchmarks\.venv\Scripts\python.exe"
    $BenchScript = Join-Path $RepoRoot "benchmarks\run_llm_benchmark.py"
    $CaiBinCandidates = @(
        (Join-Path $RepoRoot "build\Release\cai.exe"),
        (Join-Path $RepoRoot "build\Debug\cai.exe"),
        (Join-Path $RepoRoot "build\cai.exe")
    )
    $CaiBin = $CaiBinCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1

    if (-not (Test-Path -LiteralPath $PythonExe -PathType Leaf)) {
        Write-Error "Python venv not found at '$PythonExe'. Create benchmarks\.venv first."
        exit 1
    }
    if (-not (Test-Path -LiteralPath $BenchScript -PathType Leaf)) {
        Write-Error "Benchmark harness not found at '$BenchScript'."
        exit 1
    }
    if (-not $CaiBin) {
        Write-Error "Compiled cai.exe not found under build\. Run 'cmake --build build --config Release' first."
        exit 1
    }

    # Resolve output path relative to repo root when relative
    if ([System.IO.Path]::IsPathRooted($Output)) {
        $ResolvedOutput = $Output
    } else {
        $ResolvedOutput = Join-Path $RepoRoot $Output
    }

    $InvariantCulture = [System.Globalization.CultureInfo]::InvariantCulture
    $DelayStr = $RequestDelay.ToString($InvariantCulture)

    $CommonArgs = @(
        $BenchScript,
        "--base-url", $BaseUrl,
        "--model", $Model,
        "--request-delay", $DelayStr,
        "--max-tokens", "$MaxTokens",
        "--reasoning-effort", $ReasoningEffort,
        "--suite", $Suite,
        "--output", $ResolvedOutput
    )

    Write-Host ""
    Write-Host "Benchmark configuration for $Suite" -ForegroundColor Cyan
    Write-Host "  Endpoint         : $BaseUrl"
    Write-Host "  Model            : $Model"
    Write-Host "  RequestDelay     : ${DelayStr}s"
    Write-Host "  MaxTokens        : $MaxTokens"
    Write-Host "  ReasoningEffort  : $ReasoningEffort"
    Write-Host "  Output           : $ResolvedOutput"
    Write-Host "  Resume           : $Resume"
    Write-Host "  SkipSmokeTest    : $SkipSmokeTest"
    Write-Host ""

    # --- 4. Optional $SmokeTask smoke test (reused via --resume so zero quota is wasted) ---
    $useResumeForFullRun = [bool]$Resume
    if (-not $SkipSmokeTest -and -not $Resume) {
        Write-Host "[Step 1/2] Running 1-task smoke test ($SmokeTask) before full benchmark..." -ForegroundColor Cyan
        $smokeArgs = @($CommonArgs + @("--tasks", $SmokeTask))
        & $PythonExe @smokeArgs
        if ($LASTEXITCODE -ne 0) {
            Write-Error "$SmokeTask smoke test failed (exit code $LASTEXITCODE). Aborting before full suite run."
            exit $LASTEXITCODE
        }
        Write-Host "$SmokeTask smoke test completed cleanly. Proceeding to full suite run (reusing $SmokeTask via --resume)..." -ForegroundColor Green
        $useResumeForFullRun = $true
        if ($RequestDelay -gt 0) {
            Start-Sleep -Seconds $RequestDelay
        }
    }

    # --- 5. Full selected benchmark ---
    $stepLabel = if ($SkipSmokeTest -or $Resume) { "[Run]" } else { "[Step 2/2]" }
    Write-Host "$stepLabel Running full CAI $Suite vs. C++20 benchmark..." -ForegroundColor Cyan
    $fullArgs = @($CommonArgs)
    if ($useResumeForFullRun) {
        $fullArgs += "--resume"
    }

    & $PythonExe @fullArgs
    $finalExit = $LASTEXITCODE
    if ($finalExit -ne 0) {
        Write-Error "Benchmark exited with code $finalExit. Completed tasks were saved; re-run with -Resume to continue."
        exit $finalExit
    }

    Write-Host ""
    Write-Host "Report saved to $ResolvedOutput" -ForegroundColor Green
    exit 0
} finally {
    # Restore original environment variable state so keys from .env.local are not left in the shell session
    if ($null -eq $priorEnvKey) {
        Remove-Item Env:GEMINI_API_KEY -ErrorAction SilentlyContinue
    } else {
        $env:GEMINI_API_KEY = $priorEnvKey
    }
}
