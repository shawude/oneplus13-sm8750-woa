"""Build pins and report labels. This module reads no environment or local files."""
from typing import NamedTuple

class Profile(NamedTuple):
    name: str
    driver: str
    app: str
    label: str
    stock: bool = False
    return_on_failure: bool = True
    display250: bool = False
    nearby: bool = False
    station: bool = False
    rescan: bool = False


# Only explicit lab selections enable the private Wi-Fi test variants.
DEFAULT = "Q5"
PROFILES = {
    "Q5": Profile("ordered",
        "9e1340f2fa12dc0d02cc329f4d3e6964a7057413d6b30d39ec9ca7f328ed24bf",
        "5060526ab5905a855c187e8cb9ff16066fd64a1e44a258274cc9bf78f66aec70",
        "顺序修复内核", return_on_failure=False),
    "Q6": Profile("paired",
        "0a89167a94662062bd340d48a11cfc857308bf3cf27c2dfb1df8969c8a9daff8",
        "b01ebe49d7eeec83c7ef3ff21b9315c1181b2d329bc0c87badf7596cf07986c6",
        "分批补充接收缓冲区"),
    "Q7": Profile("windowed",
        "6faf2f9afd86059f5b9d1398f7767db7aa69f669343e51c4c20c9c62258aea5a",
        "10cb65f6f24103bfd93d529f2827b2f9c513d80f6c892312e90fa5c1c96214df",
        "首批 256 项"),
    "Q8": Profile("credit",
        "4212330b8d0fe58d5fe4b2facbe2310ced6881ff2237b37603c4b2c0c680e486",
        "a5c5fb32bcadc1602aca0e04198f4fe9c665bc4ed80af6ec022e2dbbd8a8a2ba",
        "WMI 回复队列"),
    "Q9": Profile("scanfill",
        "5698b3130d785a13a5fc42dbdcdb7026acccaf1c76c9d0f6d6af35c0c0ec5639",
        "c2da2255886b7ecd1c5c7a6aecfa6dfd9245d57213c0ef3a35341ed042edd44d",
        "扫描前补充接收缓冲区"),
    "Q10": Profile("modeack",
        "898db7f916508dd0b756f6a66263d1d9b302047aec426284aecf7a225d97ba23",
        "73a06bb446857c95e3341471e28e28ca61a607f3f3dfcff47128caadec1f3127",
        "等待双频模式确认"),
    "Q11": Profile("wrppage",
        "92afc1ce53cf2f1914e99ac6c28b6ea8613049dc673526ebba595a413422f283",
        "7ecd2971c153b3e86b4095103e250d23242fa4c8ac7d67a43bcd41a620df68d6",
        "写指针表单独分配一页"),
    "Q12": Profile("scanrings",
        "4685cbfec81d614e9e2751bb32bad7a3907a9be006e9a8f432c7dac60d4221ef",
        "862850c8b31b93927c4dd255b7b0d8a6d7394009c1ce26e5ec81e8dc9944e1c9",
        "建好扫描接口再配置接收队列"),
    "Q13": Profile("scanfull",
        "430af5bf26ffc7fbcd9dc47dcd887549d6aec9d18a937ba21d087e9636a02576",
        "c3e8f9077de9232bbb51f9db4d404250b82de8c7dacd2af1c946135d3eb627fc",
        "扫描事件与完整接收队列"),
    "Q14": Profile("compact",
        "44b7786776f354777c1113dc1e120cb9bac9edf7b2962b8ff85e6520081a99bf",
        "492a32891e3c8b5e0c6df6bdcdff26a39f40261c01f4547890dd665202fa88fa",
        "缩小接收队列并检查命令消费"),
    "Q15": Profile("postlast",
        "40f898d1ec2ae767537fc2d23c6ab7ea735cc31695587f21aca7da9006149591",
        "727d505d8c8653d5dedc53650d5a9178dd7cd09719d3a7d085f399b4282e2ad5",
        "接收配置完成后再投放缓冲区"),
    "Q16": Profile("pjzstock",
        "5b03b305984f6c7c575b256f483e426e4cd83fe104d93f1b15516f61be0bb70a",
        "1c3933b31d0bf882987a6987b065cba3de3a4b42222f26d7bd072b51979207ef",
        "本机原版板级配置和规则库", stock=True),
    "Q17": Profile("ce2room",
        "415ba4067d2fccb058723890b7cd5f5b4c408c468a40433ed562d7e44429833b",
        "7cbc55489c6a793fceebb9b0672828b7013d356136d6a1a1cba652a4b505510c",
        "核对控制回复长度和三条队列进度", stock=True),
    "Q18": Profile("ringack",
        "d4a654fabdb2ce51de1a5bd971814cbf708f2533980b66bb380357d82cb282aa",
        "c724c49023c4dd9cf0e277aa86b6f552e681a8fa4c4943a6d68d0f7cfd2d0995",
        "逐队列确认与固件回显", stock=True),
    "Q19": Profile("eachring",
        "0bf0cffc217a965f09ef2cd9ad4603d3d39ea1f93face4ac5ecce041e91ba278",
        "b556d2b01b4c7ed5a46b15ebda6cd731153902c9509d8a736840869fab02b58c",
        "分段核对无线控制回复", stock=True),
    "Q20": Profile("supply",
        "43472c32360367e28f75e6fea189015cff393713da027332b561a245009bddbc",
        "41abc4a37df69e173bb231adb1fe9754b8dd3befed83f91071e9868b78bcee0d",
        "共享队列就绪后先补充接收缓冲区", stock=True),
    "Q21": Profile("reverse",
        "7f3d1846a14cc3ad9a599ec3f187dd19b4b15a893cffd8a93e945dfac017968b",
        "639af85d731018dcda08e98bf42b57a6a6180c81575b811225ebc8269a72cd07",
        "先配置第二个 MAC", stock=True),
    "Q22": Profile("destfirst",
        "886ff153c160a929ad7ae1215df1e0cfd4018d47990daaf2971bf2415dbe361c",
        "6171654fefb184fa97e790c0a210076b81f3dfe622c3aec3d9d679c3c8553978",
        "先准备错误队列和接收状态队列", stock=True),
    "Q23": Profile("primed",
        "a883316beb6b5f6ba19493d5cdee4e8b602d6f6e0366537fab7028c8843fd0b0",
        "16019a58b4a5329ac341138c4b8ea5d45ea5c71bdd918e32132b1e34d938d79c",
        "先填充共享队列再交给固件", stock=True),
    "Q24": Profile("macorder",
        "287339f70146468e96d6465cf9bee30aa58623b9ac2d68b2329cab700cbd0512",
        "9dca1fec0421f449c73f8b10f4d32597068192190237567601f7cfe74ca01480",
        "核对 MAC 指针并保留首次过滤器错误", stock=True),
    "Q25": Profile("upper5",
        "5bf3612a0f845b6ab9ec149d48947a8d4b8978c3e089f91e1bb3fb6ccaf90924",
        "33b9f7a0a8b3c166bfcaba6b7da07412f9adfee3ee1c25a2a85c74617af9b349",
        "仅用第二条 MAC 路径被动扫描高频段", stock=True),
    "Q26": Profile("fwreturn",
        "2457fad9494e19a0aafff6a5dfed699614aa0601f50cc186eeaae08b10c20a9d",
        "cfebbfb270325a14ddf29f505cc8653d4400df97a4d12947e4816014a7698c8e",
        "被动监听并核对固件缓冲区回收", stock=True),
    "Q27": Profile("dualrx",
        "c21602699658c08e89953a7aa9c0e08dd62ac353bcf4d0c37fc2223e39afd2cc",
        "40fef1558d9ed49c3655d7d371ad6e28ff7cb4ced46b2d8c8c9fdfdb7a420a24",
        "双频被动扫描并核对固件结束事件", stock=True),
    "Q28": Profile("primary",
        "e4b4cfbd66914f36b44e9c839217ace4ce6a35b09b7680d7d7b10d431cea9c16",
        "983bc9e726dff6e912901e254ed88087952af2a11e6bc4850dd48723ec73a288",
        "单独验证主 MAC 和 2.4 GHz 被动扫描", stock=True),
    "Q29": Profile("plainrx",
        "4e0fcc1215106785360d5328ac3ab9a1ea71ad3cec5be63462d5c9ca7d3685ba",
        "1a0292fa428eba1670975a5232732b9b7b459ec5037fea44aa8cc6be3f445637",
        "双频预填，使用 52 字节接收队列配置", stock=True),
    "Q30": Profile("twopool",
        "35f5617abe9ffd2ac710dfe638d95cb101afc03064f372e753c786c794bf03b9",
        "49c00cbe23e142a1625795da2953b1665b9424e76288d814d56b1c61f0d8b9b3",
        "两条 512 项 MAC 队列共用 1024 项缓冲池", stock=True),
    "Q31": Profile("singlemac",
        "b26efc360d584e6813946cb4fe2850ace26ee0905769367df7e132a18fd054d5",
        "95d46f046af6ef9c04df354973d64e20231cf26df1b1829a2f6040063055bfae",
        "单 MAC 双频被动扫描和 250% 显示", stock=True, display250=True),
    "Q32": Profile("nearby",
        "0b8916e6553dc90c56ecfffe10463785b106da1d384d63683950c36a8d318144",
        "567470f05db6997323247d0c3a7c5748f42e405dfec451b77fac3550a1bae496",
        "主接收队列 2.4 GHz 扫描和本机热点列表", stock=True, display250=True, nearby=True),
    "Q33": Profile("station",
        "1f97ee98dde0011c2149a5305f56dd862a58a88c14e2fe8c4e4e235b0fb98c5e",
        "e43616354f6d1f1f892d3bf37ff796ec3a8d8499e929a35f14aaecdd51ace1c7",
        "手机手动连接和 PE 网卡测试", stock=True, display250=True, nearby=True, station=True),
    "Q34": Profile("rescan",
        "a8041e9f8e0e325b6991ff0118decd5f42843481d2596e8202132d389bbd095a",
        "a1a158f404b3e0a53f749d95d97eca586e854fa8c05c469be7b527fc3f6970ef",
        "触控恢复、手动重新扫描与热点连接", stock=True, display250=True, nearby=True, station=True, rescan=True),
    "Q35": Profile("discover",
        "5dbd3da1e78c4ba25afc7d60d3701235005ed41220b72cc97faca9f42ed24ab3",
        "48bc2c898e07054c77ed268c1ee9e0494102429747e0ac0e47e85ca8ab65d37c",
        "热点发现：延长首次监听，手动重扫时请求常规广播", stock=True, display250=True, nearby=True, station=True, rescan=True),
}
BY_DRIVER = {row.driver:tag for tag,row in PROFILES.items()}
if len(BY_DRIVER)!=len(PROFILES):
    raise ValueError("Duplicate Wi-Fi driver pin")


def select(value):
    tag=value or DEFAULT
    if tag not in PROFILES:
        raise ValueError(f"Unknown OP13_WIFI_BENCH version: {tag!r}")
    return tag, PROFILES[tag]
