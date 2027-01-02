"""Start the user's LeiaSR publisher on demand. Never read or log eye data."""
import fcntl
import os
from pathlib import Path
import stat
import subprocess
import time

TIMEOUT = 7  # The mod requests every two seconds. Tolerate short loading stalls.


def consume(marker):
    try:
        info = marker.lstat()
        if not (stat.S_ISREG(info.st_mode) and info.st_size == 0 and
                info.st_uid == os.getuid() and info.st_nlink == 1):
            return False
        marker.unlink()
        return abs(time.time() - info.st_mtime) <= TIMEOUT
    except FileNotFoundError:
        return False


def available(page):
    # hypxr-eyes obtains its own exclusive lock before publishing. Avoid
    # even opening LeiaSR when an existing session helper owns the page.
    try:
        fd = os.open(page, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return True
    except OSError:
        return False
    try:
        info = os.fstat(fd)
        if not (stat.S_ISREG(info.st_mode) and info.st_uid == os.getuid() and
                info.st_nlink == 1 and not info.st_mode & 0o077 and info.st_size in (0, 112)):
            return False
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except OSError:
        return False
    finally:
        os.close(fd)


def serve(runtime, publisher):
    marker = runtime / 'firefly-tracking/request'
    if not consume(marker):
        return
    child = None
    retry = 0
    end = time.monotonic() + TIMEOUT
    try:
        while time.monotonic() < end:
            now = time.monotonic()
            if consume(marker):
                end = now + TIMEOUT
            if (child is None or child.poll() is not None) and now >= retry:
                retry = now + TIMEOUT
                if available(runtime / 'hypxr-eyes'):
                    # Upstream prints coordinates periodically. Suppress both
                    # streams, including when run under the user journal.
                    child = subprocess.Popen([publisher, '--source', 'leia'],
                                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            time.sleep(.25)
    finally:
        if child is not None and child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=3)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()


if __name__ == '__main__':
    serve(Path(os.environ['XDG_RUNTIME_DIR']), Path(__file__).with_name('hypxr-eyes'))
