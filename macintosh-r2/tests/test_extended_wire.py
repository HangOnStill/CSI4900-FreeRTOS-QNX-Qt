"""Binary-frame to normalized-event and QNX-side live-analysis regression."""
import pathlib,socket,tempfile,unittest
import test_live_protocol as h
class TestExtendedWire(unittest.TestCase):
    run_fixture=h.TestLive.run_fixture
    def test_lifecycle_and_second_isr(self):
        task=h.fnv("SensorTask")
        data=h.frame(0,[(9,task,0,0),(1,task,0,0),(3,task,16,0),
                         (13,task,32,1),(5,2,48,0),(6,2,80,0),(14,task,96,1),
                         (4,task,112,0)])+h.frame(1,[(2,task,128,0)])
        with tempfile.TemporaryDirectory() as tmp:
            metrics=pathlib.Path(tmp)/"metrics.txt"
            r,rows=self.run_fixture(data,"--metrics-output",str(metrics))
            self.assertEqual(r.returncode,0,r.stderr)
            self.assertEqual([x[1] for x in rows],["RELEASE","SWITCH_IN","CYCLE_BEGIN","MUTEX_TAKE","ISR_ENTER","ISR_EXIT","MUTEX_GIVE","CYCLE_END","SWITCH_OUT"])
            text=metrics.read_text()
            self.assertIn("M2_JOB,id=1,release_us=0,end_us=7,response_us=7,cpu_us=5,blocked_us=0",text)
            self.assertIn("M2_ISR_SUMMARY,id=2,calls=1,inclusive_us=2,exclusive_us=2",text)
    def test_udp_snapshot_contract(self):
        task=h.fnv("SensorTask")
        data=h.frame(0,[(9,task,0,0),(1,task,0,0),(4,task,16,0),(2,task,32,0)])
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
            sock.bind(("127.0.0.1",0));sock.settimeout(2)
            r,rows=self.run_fixture(data,"--udp-host","127.0.0.1","--udp-port",str(sock.getsockname()[1]),"--udp-metrics")
            self.assertEqual(r.returncode,0,r.stderr)
            records=[sock.recv(1024).decode().strip().split(",") for _ in range(14)]
        events=[x for x in records if x[0] not in ("M2","M2_TASK")]
        self.assertEqual([x[:3] for x in events],rows)
        self.assertEqual([x[4] for x in events],["1","2","3","4"])
        snap=[x for x in records if x[0]=="M2"];tasks=[x for x in records if x[0]=="M2_TASK"]
        self.assertEqual(len(snap),2);self.assertTrue(all(len(x)==10 for x in snap))
        self.assertEqual(snap[0][1],events[0][3]);self.assertEqual(snap[0][2],"1")
        self.assertEqual(snap[-1][2],"4");self.assertEqual(len(tasks),8);self.assertTrue(all(len(x)==11 for x in tasks))
    def test_corruption_recovers_next_frame(self):
        task=h.fnv("SensorTask")
        bad=bytearray(h.frame(1,[(2,task,16,0)]));bad[-1]^=1
        data=h.frame(0,[(1,task,0,0)])+bytes(bad)+h.frame(2,[(1,task,32,0)])
        r,rows=self.run_fixture(data)
        self.assertNotEqual(r.returncode,0)
        self.assertEqual(rows[-1],["2","SWITCH_IN","1"])
        self.assertTrue(any(x[1]=="GAP" for x in rows))
        self.assertEqual([int(x[0]) for x in rows],sorted(int(x[0]) for x in rows))
