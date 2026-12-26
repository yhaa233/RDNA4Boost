# Run after the 26.3 build. Supply the matching LWJGL Windows natives JAR
# from Minecraft's libraries/org/lwjgl/lwjgl/<version> folder.
param([Parameter(Mandatory)][string]$LwjglNatives)
$ErrorActionPreference = "Stop"
$native = Split-Path $PSScriptRoot
$root = Split-Path $native
$gradle = if ($env:GRADLE_USER_HOME) { $env:GRADLE_USER_HOME } else { Join-Path $HOME ".gradle" }
$java = if ($env:JAVA_HOME) { Join-Path $env:JAVA_HOME "bin/java.exe" } else { "java" }
$client = Get-ChildItem "$root/.gradle/loom-cache" -Recurse -Filter "*clientOnly*-26.3.jar" |
    Select-Object -First 1
if (!$client) { throw "Build the Minecraft 26.3 client first" }
$dependencies = Get-ChildItem "$gradle/caches/modules-2/files-2.1" -Recurse -Filter "*.jar" |
    Where-Object Name -Match '^(fastutil-8\.5\.18|slf4j-api-2\.0\.17|guava-33\.6\.0-jre|sponge-mixin-0\.17\.5\+mixin\.0\.8\.7|lwjgl-3\.4\.3|lwjgl-vulkan-3\.4\.3)\.jar$'
$cp = @("$root/build/classes/java/client", $client.FullName, (Resolve-Path -LiteralPath $LwjglNatives).Path) + $dependencies.FullName
& $java --enable-native-access=ALL-UNNAMED -cp ($cp -join ";") "$PSScriptRoot/RenderPearlFeatures.java" "$native/build/rdna4boost_native.dll"
if ($LASTEXITCODE -ne 0) { throw "RenderPearl test failed ($LASTEXITCODE)" }
