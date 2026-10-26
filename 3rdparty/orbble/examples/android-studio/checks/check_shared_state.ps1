param([string]$GradleUserHome = "build/gradle-user-home")
$ErrorActionPreference = "Stop"
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\..\.."))
if (-not [IO.Path]::IsPathRooted($GradleUserHome)) { $GradleUserHome = Join-Path $repoRoot $GradleUserHome }
$modules = Join-Path $GradleUserHome "caches\modules-2\files-2.1"
function Get-CachedJar([string]$Module) {
    $jar = Get-ChildItem -LiteralPath (Join-Path $modules $Module) -Recurse -Filter *.jar | Select-Object -First 1
    if ($null -eq $jar) { throw "Missing cached dependency: $Module" }
    return $jar.FullName
}
$compiler = Get-CachedJar "org.jetbrains.kotlin\kotlin-compiler-embeddable\1.9.23"
$stdlib = Get-CachedJar "org.jetbrains.kotlin\kotlin-stdlib\1.9.23"
$trove = Get-CachedJar "org.jetbrains.intellij.deps\trove4j"
$annotations = Get-CachedJar "org.jetbrains\annotations"
$java = "D:\AndroidDev\jdk17\bin\java.exe"
if (-not [string]::IsNullOrWhiteSpace($env:JAVA_HOME)) { $java = Join-Path $env:JAVA_HOME "bin\java.exe" }
$outputDir = Join-Path $repoRoot "build\android-example\shared-state-checks"
New-Item -ItemType Directory -Path $outputDir -Force | Out-Null
$sources = Join-Path $repoRoot "examples\android-studio\app\src\main\java\com\orb\orbble"
$compilerClasspath = @($compiler, $stdlib, $trove, $annotations) -join ";"
& $java -cp $compilerClasspath org.jetbrains.kotlin.cli.jvm.K2JVMCompiler -no-stdlib -no-reflect -classpath $stdlib -d $outputDir `
    (Join-Path $sources "OrbBleScanDevice.kt") (Join-Path $sources "OrbBleBatchProvisionResponse.kt") `
    (Join-Path $sources "demo\DemoUiState.kt") (Join-Path $sources "demo\BatchProvisioningStress.kt") `
    (Join-Path $PSScriptRoot "SharedDeviceStateChecks.kt")
if ($LASTEXITCODE -ne 0) { throw "Shared state checks did not compile." }
& $java -cp "$outputDir;$stdlib" com.orb.orbble.demo.SharedDeviceStateChecksKt
if ($LASTEXITCODE -ne 0) { throw "Shared state checks failed." }
