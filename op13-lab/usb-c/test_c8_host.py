"""C8 retains the Q4 numeric schema with Q4R and Q5 drivers."""
from pathlib import Path
from contextlib import redirect_stdout
import io
import tempfile
import unittest
from unittest.mock import patch, Mock
import uefi_link
from test_c5_host import Phone,NEXT,ACK
from test_c7_host import frame as c7
from test_usb import FAKE_PATH
import host_link as h

Q5=b"9e1340f2fa12dc0d02cc329f4d3e6964a7057413d6b30d39ec9ca7f328ed24bf"
Q4=b"c2a809d9ca8560f112ad4ebd57bdf49e7bc67f2f0b4055afe4725812c3d68194"
def frame(n=0,echo=b"00000000"):
    return c7(n,echo).replace(b"usb_c7 ",b"usb_c8 ",1).replace(Q4,Q5,1)

class Host8(unittest.TestCase):
    def test_compatible_receiver(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00),redirect_stdout(io.StringIO()) as log:
            phone=Phone(frame(),frame(1,b"ABCDEF01"))
            path=phone.receive(FAKE_PATH,Path(d).resolve())
            self.assertEqual(phone.writes,[NEXT,ACK])
            self.assertIn("Q5",log.getvalue())
            self.assertIn("测试失败",log.getvalue())
            self.assertIn(b"wifi_q4 ",path.read_bytes())
            self.assertIn(b"usb_c8 ",path.read_bytes())

    def test_bench_versions(self):
        for tag,digest in [("Q6",b"0a89167a94662062bd340d48a11cfc857308bf3cf27c2dfb1df8969c8a9daff8"),
                           ("Q7",b"6faf2f9afd86059f5b9d1398f7767db7aa69f669343e51c4c20c9c62258aea5a"),
                           ("Q8",b"4212330b8d0fe58d5fe4b2facbe2310ced6881ff2237b37603c4b2c0c680e486"),
                           ("Q9",b"5698b3130d785a13a5fc42dbdcdb7026acccaf1c76c9d0f6d6af35c0c0ec5639"),
                           ("Q10",b"898db7f916508dd0b756f6a66263d1d9b302047aec426284aecf7a225d97ba23"),
                           ("Q11",b"92afc1ce53cf2f1914e99ac6c28b6ea8613049dc673526ebba595a413422f283"),
                           ("Q12",b"4685cbfec81d614e9e2751bb32bad7a3907a9be006e9a8f432c7dac60d4221ef"),
                           ("Q13",b"430af5bf26ffc7fbcd9dc47dcd887549d6aec9d18a937ba21d087e9636a02576"),
                           ("Q14",b"44b7786776f354777c1113dc1e120cb9bac9edf7b2962b8ff85e6520081a99bf"),
                           ("Q15",b"40f898d1ec2ae767537fc2d23c6ab7ea735cc31695587f21aca7da9006149591"),
                           ("Q16",b"5b03b305984f6c7c575b256f483e426e4cd83fe104d93f1b15516f61be0bb70a"),
                           ("Q17",b"415ba4067d2fccb058723890b7cd5f5b4c408c468a40433ed562d7e44429833b"),
                           ("Q18",b"d4a654fabdb2ce51de1a5bd971814cbf708f2533980b66bb380357d82cb282aa"),
                           ("Q19",b"0bf0cffc217a965f09ef2cd9ad4603d3d39ea1f93face4ac5ecce041e91ba278"),
                           ("Q20",b"43472c32360367e28f75e6fea189015cff393713da027332b561a245009bddbc"),
                           ("Q21",b"7f3d1846a14cc3ad9a599ec3f187dd19b4b15a893cffd8a93e945dfac017968b"),
                           ("Q22",b"886ff153c160a929ad7ae1215df1e0cfd4018d47990daaf2971bf2415dbe361c"),
                           ("Q23",b"a883316beb6b5f6ba19493d5cdee4e8b602d6f6e0366537fab7028c8843fd0b0"),
                           ("Q24",b"287339f70146468e96d6465cf9bee30aa58623b9ac2d68b2329cab700cbd0512"),
                           ("Q25",b"5bf3612a0f845b6ab9ec149d48947a8d4b8978c3e089f91e1bb3fb6ccaf90924"),
                           ("Q26",b"2457fad9494e19a0aafff6a5dfed699614aa0601f50cc186eeaae08b10c20a9d"),
                           ("Q27",b"c21602699658c08e89953a7aa9c0e08dd62ac353bcf4d0c37fc2223e39afd2cc"),
                           ("Q28",b"e4b4cfbd66914f36b44e9c839217ace4ce6a35b09b7680d7d7b10d431cea9c16"),
                           ("Q29",b"4e0fcc1215106785360d5328ac3ab9a1ea71ad3cec5be63462d5c9ca7d3685ba"),
                           ("Q30",b"35f5617abe9ffd2ac710dfe638d95cb101afc03064f372e753c786c794bf03b9"),
                           ("Q31",b"b26efc360d584e6813946cb4fe2850ace26ee0905769367df7e132a18fd054d5"),
                           ("Q32",b"0b8916e6553dc90c56ecfffe10463785b106da1d384d63683950c36a8d318144"),
                           ("Q33",b"1f97ee98dde0011c2149a5305f56dd862a58a88c14e2fe8c4e4e235b0fb98c5e"),
                           ("Q34",b"a8041e9f8e0e325b6991ff0118decd5f42843481d2596e8202132d389bbd095a"),
                           ("Q35",b"5dbd3da1e78c4ba25afc7d60d3701235005ed41220b72cc97faca9f42ed24ab3")]:
            body=h.parse(frame().replace(Q5,digest))
            message=h.wifi_info(body)
            self.assertIn(tag,message)
            self.assertIn("测试失败",message)
            self.assertNotIn("Q5",message)

    def test_same_listener_switches_once(self):
        pc=Mock()
        pc.presence.return_value=()
        pc.interfaces.side_effect=[[],[],[],[FAKE_PATH]]
        pc.receive.return_value.read_text.return_value="sample"
        fw=Mock()
        fw.interfaces.side_effect=[["firmware"],["firmware"],[],[]]
        with patch.object(h,"Link",return_value=pc),patch.object(uefi_link,"Firmware",return_value=fw),\
             patch.object(uefi_link,"receive_once") as handshake,patch.object(h.time,"sleep"),redirect_stdout(io.StringIO()):
            self.assertTrue(h.listen(10,2,include_uefi=True))
            handshake.assert_called_once_with(fw,"firmware")
            pc.receive.assert_called_once_with(FAKE_PATH,samples=2)

    def test_no_interleaving(self):
        with tempfile.TemporaryDirectory() as d,patch.object(h.secrets,"randbelow",return_value=0xabcdef00):
            for a,b in [(frame(),c7(1,b"ABCDEF01")),(c7(),frame(1,b"ABCDEF01"))]:
                phone=Phone(a,b)
                self.assertRaises(ValueError,phone.receive,FAKE_PATH,Path(d).resolve())
                self.assertEqual(phone.writes,[NEXT])
            self.assertFalse(list(Path(d).iterdir()))
if __name__=="__main__":unittest.main()
