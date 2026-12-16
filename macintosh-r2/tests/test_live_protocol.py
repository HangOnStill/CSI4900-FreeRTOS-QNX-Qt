"""Host fixture regression. Build first with build_host.sh or build_host.cmd."""
import csv, os, pathlib, socket, struct, subprocess, tempfile, unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
BIN=ROOT/"build"/("uart_collector_v1_host.exe" if os.name=="nt" else "uart_collector_v1")
def crc(data):
    v=0xffff
    for b in data:
        v^=b<<8
        for _ in range(8): v=((v<<1)^0x1021)&65535 if v&0x8000 else (v<<1)&65535
    return v
def fnv(s):
    h=2166136261
    for b in s.encode(): h=((h^b)*16777619)&0xffffffff
    return h
def frame(seq,events,version=2):
    body=struct.pack("<B H I B",version,10+13*len(events),seq,len(events))+b"".join(struct.pack("<BIII",*e) for e in events)
    return b"\xa5\x5a"+body+struct.pack("<H",crc(body))
class TestLive(unittest.TestCase):
    def run_fixture(self, data, *extra):
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d)/"capture.bin";p.write_bytes(data)
            r=subprocess.run([str(BIN),"--fixture",str(p),*extra],capture_output=True,text=True,timeout=10)
        return r, list(csv.reader(r.stdout.splitlines()))
    def test_drain_and_fractional_clock(self):
        task=fnv("SensorTask")
        data=b"".join(frame(i,[(1 if i%2==0 else 2,task,i*25,0)]) for i in range(40))
        r,rows=self.run_fixture(data)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual(len(rows),40)
        self.assertEqual([int(x[0]) for x in rows],[i*25//16 for i in range(40)])
    def test_events_and_gap(self):
        task=fnv("SensorTask")
        data=frame(0,[(1,task,0,0),(3,task,16,0),(5,7,32,0),(6,7,64,0),(4,task,80,0)])+frame(2,[(7,4,96,0),(2,task,112,0)])
        r,rows=self.run_fixture(data)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual([x[1] for x in rows],["SWITCH_IN","CYCLE_BEGIN","ISR_ENTER","ISR_EXIT","CYCLE_END","GAP","TRACE_LOSS","SWITCH_OUT"])
        ts=[int(x[0]) for x in rows];self.assertEqual(ts,sorted(ts))
    def test_legacy_and_wrap(self):
        task=fnv("SensorTask")
        r,rows=self.run_fixture(frame(0,[(1,task,0xfffffff0,0),(8,1,0,0),(2,task,16,0)],1))
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual(rows,[["0","SWITCH_IN","1"],["1","TIMER_ISR","1"],["2","SWITCH_OUT","1"]])
    def test_udp_sequence(self):
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
            s.bind(("127.0.0.1",0));s.settimeout(2)
            data=frame(0,[(1,fnv("SensorTask"),0,0),(2,fnv("SensorTask"),16,0)])
            r,rows=self.run_fixture(data,"--udp-host","127.0.0.1","--udp-port",str(s.getsockname()[1]))
            self.assertEqual(r.returncode,0,r.stderr)
            p=[s.recv(256).decode().strip().split(",") for _ in range(2)]
            self.assertEqual([x[:3] for x in p],rows)
            self.assertEqual(p[0][3],p[1][3]);self.assertEqual([x[4] for x in p],["1","2"])
    def test_truncated(self):
        r,rows=self.run_fixture(frame(0,[(1,fnv("SensorTask"),0,0)])[:-1])
        self.assertNotEqual(r.returncode,0)
        self.assertEqual(rows[-1][1],"GAP")
if __name__=="__main__": unittest.main()
