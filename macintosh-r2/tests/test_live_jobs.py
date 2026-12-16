"""Explicit release/complete and blocking semantics. No hardware timing claims."""
import unittest
import test_live_metrics as helper

class TestJobs(unittest.TestCase):
    run_trace = helper.TestLiveMetrics.run_trace
    def test_deadline_and_mutex_wait(self):
        r=self.run_trace(["0,RELEASE,1","0,SWITCH_IN,1","20,MUTEX_TAKE,1","30,BLOCK,1","30,SWITCH_OUT,1","30,SWITCH_IN,5","100040,UNBLOCK,1","100040,SWITCH_OUT,5","100040,SWITCH_IN,1","100050,MUTEX_GIVE,1","100060,CYCLE_END,1","100060,SWITCH_OUT,1"])
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn("response_us=100060,cpu_us=50,blocked_us=100010",r.stdout)
        self.assertIn("code=DEADLINE_MISS,id=1",r.stdout)
        self.assertIn("deadline_misses=1",r.stdout)
        self.assertIn("mutex_takes=1,mutex_gives=1",r.stdout)
    def test_no_job_without_release(self):
        r=self.run_trace(["0,SWITCH_IN,1","10,CYCLE_BEGIN,1","20,CYCLE_END,1","30,SWITCH_OUT,1"])
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn("M2_JOB_SUMMARY,id=1,jobs=0",r.stdout)
    def test_gap_discards_job(self):
        r=self.run_trace(["0,RELEASE,1","0,SWITCH_IN,1","10,GAP,-1","20,CYCLE_END,1"])
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn("M2_JOB_SUMMARY,id=1,jobs=0",r.stdout)
        self.assertIn("invalid=1,open=0",r.stdout)
    def test_two_isr_sources(self):
        r=self.run_trace(["0,SWITCH_IN,1","10,ISR_ENTER,7","12,ISR_ENTER,2","14,ISR_EXIT,2","20,ISR_EXIT,7","30,SWITCH_OUT,1"])
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn("M2_ISR_SUMMARY,id=2,calls=1,inclusive_us=2,exclusive_us=2",r.stdout)
        self.assertIn("M2_ISR_SUMMARY,id=7,calls=1,inclusive_us=10,exclusive_us=8",r.stdout)
    def test_long_source_duration(self):
        # 30 minutes of synthetic source time, NOT a 30-minute physical run.
        lines=["0,SWITCH_IN,5"]
        for i in range(1,18001):
            t=i*100000
            lines.extend([f"{t},SWITCH_OUT,5",f"{t},SWITCH_IN,5"])
        import tempfile,pathlib,subprocess
        with tempfile.TemporaryDirectory() as d:
            f=pathlib.Path(d)/"trace.csv";f.write_text("\n".join(lines)+"\n")
            r=subprocess.run([str(helper.BIN),"--live",str(helper.ROOT/"fixtures/live_config.csv"),str(f),"100000"],capture_output=True,text=True,timeout=15)
        self.assertEqual(r.returncode,0,r.stdout[-2000:]+r.stderr)
        self.assertIn("M2_SESSION,elapsed_us=1800000000,task_us=0,isr_us=0,idle_us=1800000000,unknown_us=0",r.stdout)
