# Builds C:\bin\photo_drop\photos_to_pc.apk. No Android Studio, no Gradle.
# The signing key is src\app_signing.keystore: keep it, or the phones will refuse an updated app.
$ErrorActionPreference = 'Stop'
$src  = $PSScriptRoot
$app  = "$src\app"
$sdk  = 'C:\bin\android_build'
$bt   = "$sdk\build-tools\android-15"
$jar  = "$sdk\platform\android-35\android.jar"
$env:JAVA_HOME = (Get-ChildItem "$sdk\jdk" -Directory | Select-Object -First 1).FullName
$jbin = "$env:JAVA_HOME\bin"
$out  = Join-Path $env:TEMP 'photos_to_pc_build'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory "$out\classes", "$out\dex" | Out-Null
function Assert-Ok($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed" } }

& "$bt\aapt2.exe" compile --dir "$app\res" -o "$out\res.zip";                                   Assert-Ok 'aapt2 compile'
& "$bt\aapt2.exe" link -o "$out\unaligned.apk" -I $jar --manifest "$app\AndroidManifest.xml" "$out\res.zip"; Assert-Ok 'aapt2 link'
$java = Get-ChildItem "$app\java" -Recurse -Filter *.java | ForEach-Object FullName
& "$jbin\javac.exe" -encoding UTF-8 --release 8 -classpath $jar -d "$out\classes" $java;        Assert-Ok 'javac'
& "$jbin\jar.exe" cf "$out\classes.jar" -C "$out\classes" .;                                    Assert-Ok 'jar'
& "$bt\d8.bat" --release --min-api 29 --lib $jar --output "$out\dex" "$out\classes.jar";        Assert-Ok 'd8'
& "$jbin\jar.exe" uf "$out\unaligned.apk" -C "$out\dex" classes.dex;                            Assert-Ok 'jar dex'
& "$bt\zipalign.exe" -f -p 4 "$out\unaligned.apk" "$out\aligned.apk";                           Assert-Ok 'zipalign'
$ks = "$src\app_signing.keystore"
$keytoolPassword = @()
$signerPassword = @()
if ($env:PHOTO_DROP_KEYSTORE_PASSWORD) {
    $keytoolPassword = @('-storepass:env', 'PHOTO_DROP_KEYSTORE_PASSWORD', '-keypass:env', 'PHOTO_DROP_KEYSTORE_PASSWORD')
    $signerPassword = @('--ks-pass', 'env:PHOTO_DROP_KEYSTORE_PASSWORD')
}
if (-not (Test-Path $ks)) {
    & "$jbin\keytool.exe" -genkeypair -keystore $ks @keytoolPassword -alias app -keyalg RSA -keysize 2048 -validity 20000 -dname 'CN=Photos to PC'
    Assert-Ok 'keytool'
}
$apk = Join-Path (Split-Path $src) 'photos_to_pc.apk'
& "$bt\apksigner.bat" sign --ks $ks @signerPassword --out "$out\signed.apk" "$out\aligned.apk"; Assert-Ok 'apksigner'
& "$bt\apksigner.bat" verify "$out\signed.apk";                                                 Assert-Ok 'verify'
Copy-Item "$out\signed.apk" $apk -Force
Remove-Item $out -Recurse -Force
"Built $apk"
