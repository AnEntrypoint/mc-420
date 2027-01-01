import concurrent.futures
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "lesson-sounds"))
import lesson

AT_ONCE = 24


def render(jobs, workers=None):
    def some(part):
        done = subprocess.run([lesson.bench_path(), "--serve"], input="".join(lesson.ask(*j) for j in part).encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if done.returncode:
            raise lesson.Wrong(done.stderr.decode()[-400:])
        x = np.frombuffer(done.stdout, dtype=np.float32)
        out, at = [], 0
        for _, clips, _ in part:
            here = []
            for seconds, _ in clips:
                n = lesson.samples(seconds)
                here.append(x[at:at + n].astype(np.float64))
                at += n
            out.append(here)
        if at != len(x):
            raise lesson.Wrong("the bench gave %d samples, %d were asked" % (len(x), at))
        return out

    parts = [jobs[k:k + AT_ONCE] for k in range(0, len(jobs), AT_ONCE)]
    with concurrent.futures.ThreadPoolExecutor(workers or os.cpu_count() or 1) as pool:
        for one in pool.map(some, parts):
            yield from one
