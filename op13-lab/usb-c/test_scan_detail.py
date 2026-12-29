"""Only distinguish scan setup, submission and response when a frame proves it."""
import unittest
import host_link as h
from test_c9_host import frame

STALL=b"rx_fill stalled=185 sel=0 hp=32 tp=28"
SEND=b"rx_fill scan_submit rc=0 cr=1"
START=(b"rx_fill scan_pt=2 rc=0 cr=1 ce2=180/180 ev=14 last=1d011 raw=0 "
       b"bad=0 other=0 map=0 mask=0 reason=0 mgmt=0")

class Details(unittest.TestCase):
    def test_setup(self):
        info=h.scan_detail([STALL])
        self.assertIn("185",info)
        self.assertIn("32/28",info)
        self.assertNotIn("已提交",info)
        self.assertIn("过滤器",h.scan_detail([STALL.replace(b"sel=0",b"sel=1")]))
        self.assertFalse(h.scan_detail([STALL.replace(b"tp=28",b"tp=32")]))

    def test_first_filter_failure(self):
        first=b"rx_fill stalled=161 sel=1 hp=40 tp=36"
        second=b"rx_fill stalled=169 sel=1 hp=44 tp=36"
        self.assertIn("过滤器 161",h.scan_detail([first,second]))
        self.assertIn("过滤器 169",h.scan_detail([first,b"rx_fill scan_pt=0 rc=0",second]))

    def test_submission(self):
        self.assertIn("没有启动确认记录",h.scan_detail([SEND]))
        self.assertIn("没有收到扫描事件",h.scan_detail([SEND,START]))
        self.assertIn("返回 -11",h.scan_detail([SEND.replace(b"rc=0",b"rc=-11")]))
        raw=START.replace(b"raw=0",b"raw=1")
        self.assertFalse(h.scan_detail([SEND,raw]))
        self.assertIn("解析失败 1",h.scan_detail([SEND,raw.replace(b"bad=0",b"bad=1")]))
        self.assertIn("接口未匹配 1",h.scan_detail([SEND,raw.replace(b"other=0",b"other=1")]))

    def test_no_guessing(self):
        self.assertFalse(h.scan_detail([START]))
        self.assertFalse(h.scan_detail([STALL,SEND]))
        self.assertFalse(h.scan_detail([STALL+b" suffix"]))
        self.assertIn("没有收到扫描事件",h.scan_detail([STALL,b"rx_fill scan_pt=0 rc=0",SEND,START]))
        self.assertFalse(h.scan_detail([]))

    def test_path(self):
        path=b"rx_fill path tried=4 passed=3 last=1600 miss=169 rc=-110"
        self.assertIn("补充缓冲区后有回复",h.control_detail([path]))
        self.assertIn("MAC 队列 169",h.control_detail([path]))
        self.assertEqual(h.control_detail([path,path]),"")
        for invalid in (b"last=0 miss=0 rc=-110",b"last=1600 miss=400 rc=-110",b"last=161 miss=169 rc=0"):
            self.assertFalse(h.control_detail([b"rx_fill path tried=4 passed=3 "+invalid]))
        self.assertFalse(h.control_detail([path.replace(b"passed=3",b"passed=0")]))

    def test_bands(self):
        bands=b"rx_fill bands count=4 b24=3 b5=1 other=0"
        self.assertEqual(h.band_detail([bands],4),"2.4 GHz 3 个，5 GHz 1 个。")
        self.assertFalse(h.band_detail([bands],3))
        self.assertFalse(h.band_detail([bands,bands],4))
        self.assertFalse(h.band_detail([bands.replace(b"b24=3",b"b24=4")],4))
        self.assertFalse(h.band_detail([bands+b" unrelated"],4))
        self.assertTrue(h.band_detail([bands,b"rx_fill scan_pt=0 rc=0",bands],4))
        self.assertFalse(h.band_detail([bands,b"rx_fill scan_pt=0 rc=0"],4))

    def test_scan_end(self):
        end=b"rx_fill scan_end ok=1 start=1 done=1 reason=0 late=0 visits=20 exits=17 mgmt=23"
        self.assertIn("固件已确认本次扫描正常结束",h.scan_end([end]))
        self.assertIn("管理帧事件 23 条",h.scan_end([end]))
        self.assertFalse(h.scan_end([end,end]))
        self.assertTrue(h.scan_end([end,b"rx_fill scan_pt=0 rc=0",end]))
        for a,b in ((b"reason=0",b"reason=1"),(b"start=1",b"start=2"),
                    (b"done=1",b"done=0"),(b"visits=20",b"visits=21"),
                    (b"exits=17",b"exits=99"),(b"mgmt=23",b"mgmt=xx")):
            self.assertFalse(h.scan_end([end.replace(a,b)]))
        fail=end.replace(b"ok=1",b"ok=0")
        self.assertIn("中止",h.scan_end([fail]))
        self.assertIn("原因 3",h.scan_end([fail.replace(b"reason=0",b"reason=3")]))
        no=fail.replace(b"done=1 reason=0 late=0",b"done=0 reason=4294967295 late=4")
        self.assertIn("没有匹配",h.scan_end([no]))
        self.assertIn("4 条事件",h.scan_end([no]))
        data=frame().rstrip(b"\0").replace(b"END\n",end+b"\nEND\n")
        result=lambda raw:h.wifi_info(h.parse(raw.ljust(h.REPORT_LEN,b"\0")))
        self.assertIn("固件已确认",result(data))
        self.assertNotIn("固件已确认",result(data.replace(b"source=1",b"source=2")))
        self.assertNotIn("固件已确认",result(data.replace(b"win32=0",b"win32=5")))

    def test_c9_frame(self):
        data=frame().rstrip(b"\0").replace(b"END\n",STALL+b"\nEND\n")
        result=lambda raw:h.wifi_info(h.parse(raw.ljust(h.REPORT_LEN,b"\0")))
        self.assertIn("CE4",result(data))
        self.assertNotIn("CE4",result(data.replace(b"source=1",b"source=2")))
        self.assertNotIn("CE4",result(data.replace(b"win32=0",b"win32=5")))

if __name__=="__main__":unittest.main()
