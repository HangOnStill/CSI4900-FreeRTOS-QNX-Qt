"""Candidate live-mode R2 regression using the existing C CLI."""
import pathlib, subprocess, tempfile, unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
BIN=ROOT/"build"/"trace_metrics_v2_host.exe"
class TestLiveMetrics(unittest.TestCase):
    def run_trace(self, lines):
        with tempfile.TemporaryDirectory() as d:
            f=pathlib.Path(d)/"trace.csv";f.write_text("\n".join(lines)+"\n")
            return subprocess.run([str(BIN),"--live",str(ROOT/"fixtures/live_config.csv"),str(f),"100"],capture_output=True,text=True,timeout=10)
    def test_exclusive_accounting(self):
        r=self.run_trace(["0,SWITCH_IN,1","10,CYCLE_BEGIN,1","20,ISR_ENTER,7","35,ISR_EXIT,7","40,CYCLE_END,1","50,SWITCH_OUT,1","50,SWITCH_IN,5","100,SWITCH_OUT,5"])
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn("elapsed_us=100,task_us=35,isr_us=15,idle_us=50,unknown_us=0",r.stdout)
        self.assertIn("calls=1,inclusive_us=15,exclusive_us=15,max_inclusive_us=15",r.stdout)
    def test_gap_invalidates_isr(self):
        r=self.run_trace(["0,SWITCH_IN,1","10,ISR_ENTER,7","20,TRACE_LOSS,3","30,SWITCH_IN,2","40,SWITCH_OUT,2"])
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn("elapsed_us=40,task_us=20,isr_us=0,idle_us=0,unknown_us=20",r.stdout)
        self.assertIn("calls=0,inclusive_us=0,exclusive_us=0,max_inclusive_us=0",r.stdout)
        self.assertIn("incomplete=1",r.stdout)
if __name__=="__main__":unittest.main()
