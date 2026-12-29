"""One verified source for the WinPE, stick and Ethernet builds."""
from pathlib import Path
import hashlib
import os

ROOT = Path(__file__).resolve().parent
TAG = "Q5"
DRIVER = ROOT.parent / "WOA-Driver-Piano" / "PianoWcn7860" / "out" / "q5-ordered" / "PianoWcn7860.sys"
DRIVER_HASH = "9e1340f2fa12dc0d02cc329f4d3e6964a7057413d6b30d39ec9ca7f328ed24bf"
LEGACY_HASH = "89ebd37262a0312e7eeefe388325f0e9b6d843be64f7e88a1899f7f35526af87"
APP = ROOT / "out" / TAG / "arm64" / "OP13-WiFi.exe"
APP_HASH = "5060526ab5905a855c187e8cb9ff16066fd64a1e44a258274cc9bf78f66aec70"

# Only opt-in private bench builds select the experimental driver. The
# installed kit, signed C8 executable and archived Q5 images stay unchanged.
if os.environ.get("OP13_WIFI_BENCH")=="Q6":
    TAG="Q6"
    DRIVER=DRIVER.parent.parent/"q6-paired"/DRIVER.name
    DRIVER_HASH="0a89167a94662062bd340d48a11cfc857308bf3cf27c2dfb1df8969c8a9daff8"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="b01ebe49d7eeec83c7ef3ff21b9315c1181b2d329bc0c87badf7596cf07986c6"

if os.environ.get("OP13_WIFI_BENCH")=="Q7":
    TAG="Q7"
    DRIVER=DRIVER.parent.parent/"q7-windowed"/DRIVER.name
    DRIVER_HASH="6faf2f9afd86059f5b9d1398f7767db7aa69f669343e51c4c20c9c62258aea5a"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="10cb65f6f24103bfd93d529f2827b2f9c513d80f6c892312e90fa5c1c96214df"

if os.environ.get("OP13_WIFI_BENCH")=="Q8":
    TAG="Q8"
    DRIVER=DRIVER.parent.parent/"q8-credit"/DRIVER.name
    DRIVER_HASH="4212330b8d0fe58d5fe4b2facbe2310ced6881ff2237b37603c4b2c0c680e486"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="a5c5fb32bcadc1602aca0e04198f4fe9c665bc4ed80af6ec022e2dbbd8a8a2ba"

if os.environ.get("OP13_WIFI_BENCH")=="Q9":
    TAG="Q9"
    DRIVER=DRIVER.parent.parent/"q9-scanfill"/DRIVER.name
    DRIVER_HASH="5698b3130d785a13a5fc42dbdcdb7026acccaf1c76c9d0f6d6af35c0c0ec5639"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="c2da2255886b7ecd1c5c7a6aecfa6dfd9245d57213c0ef3a35341ed042edd44d"

if os.environ.get("OP13_WIFI_BENCH")=="Q10":
    TAG="Q10"
    DRIVER=DRIVER.parent.parent/"q10-modeack"/DRIVER.name
    DRIVER_HASH="898db7f916508dd0b756f6a66263d1d9b302047aec426284aecf7a225d97ba23"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="73a06bb446857c95e3341471e28e28ca61a607f3f3dfcff47128caadec1f3127"

if os.environ.get("OP13_WIFI_BENCH")=="Q11":
    TAG="Q11"
    DRIVER=DRIVER.parent.parent/"q11-wrppage"/DRIVER.name
    DRIVER_HASH="92afc1ce53cf2f1914e99ac6c28b6ea8613049dc673526ebba595a413422f283"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="7ecd2971c153b3e86b4095103e250d23242fa4c8ac7d67a43bcd41a620df68d6"

if os.environ.get("OP13_WIFI_BENCH")=="Q12":
    TAG="Q12"
    DRIVER=DRIVER.parent.parent/"q12-scanrings"/DRIVER.name
    DRIVER_HASH="4685cbfec81d614e9e2751bb32bad7a3907a9be006e9a8f432c7dac60d4221ef"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="862850c8b31b93927c4dd255b7b0d8a6d7394009c1ce26e5ec81e8dc9944e1c9"

if os.environ.get("OP13_WIFI_BENCH")=="Q13":
    TAG="Q13"
    DRIVER=DRIVER.parent.parent/"q13-scanfull"/DRIVER.name
    DRIVER_HASH="430af5bf26ffc7fbcd9dc47dcd887549d6aec9d18a937ba21d087e9636a02576"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="c3e8f9077de9232bbb51f9db4d404250b82de8c7dacd2af1c946135d3eb627fc"

if os.environ.get("OP13_WIFI_BENCH")=="Q14":
    TAG="Q14"
    DRIVER=DRIVER.parent.parent/"q14-compact"/DRIVER.name
    DRIVER_HASH="44b7786776f354777c1113dc1e120cb9bac9edf7b2962b8ff85e6520081a99bf"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="492a32891e3c8b5e0c6df6bdcdff26a39f40261c01f4547890dd665202fa88fa"

if os.environ.get("OP13_WIFI_BENCH")=="Q15":
    TAG="Q15"
    DRIVER=DRIVER.parent.parent/"q15-postlast"/DRIVER.name
    DRIVER_HASH="40f898d1ec2ae767537fc2d23c6ab7ea735cc31695587f21aca7da9006149591"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="727d505d8c8653d5dedc53650d5a9178dd7cd09719d3a7d085f399b4282e2ad5"

if os.environ.get("OP13_WIFI_BENCH")=="Q16":
    TAG="Q16"
    DRIVER=DRIVER.parent.parent/"q16-pjzstock"/DRIVER.name
    DRIVER_HASH="5b03b305984f6c7c575b256f483e426e4cd83fe104d93f1b15516f61be0bb70a"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="1c3933b31d0bf882987a6987b065cba3de3a4b42222f26d7bd072b51979207ef"

if os.environ.get("OP13_WIFI_BENCH")=="Q17":
    TAG="Q17"
    DRIVER=DRIVER.parent.parent/"q17-ce2room"/DRIVER.name
    DRIVER_HASH="415ba4067d2fccb058723890b7cd5f5b4c408c468a40433ed562d7e44429833b"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="7cbc55489c6a793fceebb9b0672828b7013d356136d6a1a1cba652a4b505510c"

if os.environ.get("OP13_WIFI_BENCH")=="Q18":
    TAG="Q18"
    DRIVER=DRIVER.parent.parent/"q18-ringack"/DRIVER.name
    DRIVER_HASH="d4a654fabdb2ce51de1a5bd971814cbf708f2533980b66bb380357d82cb282aa"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="c724c49023c4dd9cf0e277aa86b6f552e681a8fa4c4943a6d68d0f7cfd2d0995"

if os.environ.get("OP13_WIFI_BENCH")=="Q19":
    TAG="Q19"
    DRIVER=DRIVER.parent.parent/"q19-eachring"/DRIVER.name
    DRIVER_HASH="0bf0cffc217a965f09ef2cd9ad4603d3d39ea1f93face4ac5ecce041e91ba278"
    APP=ROOT/"out"/TAG/"arm64"/APP.name
    APP_HASH="b556d2b01b4c7ed5a46b15ebda6cd731153902c9509d8a736840869fab02b58c"

def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()

def verify_release(app=APP):
    if sha(app)!=APP_HASH or sha(app.parent/"101.bin")!=DRIVER_HASH:
        raise ValueError(f"{TAG} 程序或驱动不匹配，请重新核对构建产物。")
    from verify import inspect_app
    inspect_app(app,app.parent/"101.bin",tag=TAG)
    return app
