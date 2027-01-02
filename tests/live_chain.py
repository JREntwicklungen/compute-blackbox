# SPDX-License-Identifier: GPL-3.0-only
import sys
import unittest
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import live_chain as m


class TestMarker(unittest.TestCase):
    def setUp(self):
        raw = bytearray(b'\xff'*m.d.SIZE)
        raw[m.RECORD+6:m.RECORD+8] = b'AT'
        import struct
        struct.pack_into('<H',raw,m.RECORD,m.d.crc(raw[m.RECORD+2:m.RECORD+80]))
        self.raw = bytes(raw)
        self.chip = SimpleNamespace(io=512,flash_id=0xeb6014)
        for mock in (patch.object(m.d,'boot_profile'),
                     patch.object(m,'APPS',{m.d.digest(raw[16384:344064]).hex():'fixture'}),
                     patch.object(m,'STAGE',m.d.digest(raw[0xe0000:m.END]).hex())):
            mock.start()
            self.addCleanup(mock.stop)
        self.target = m.plan(self.raw,self.chip.flash_id)[1]

    def test_refusals(self):
        for offset in [16384,0xe0000,m.BASE,m.RECORD,m.END-1]:
            bad = bytearray(self.raw)
            bad[offset] ^= 1
            with self.assertRaises(ValueError):
                m.plan(bad,self.chip.flash_id)
        with self.assertRaises(ValueError):
            m.plan(self.raw,0x856014)
        with self.assertRaises(ValueError):
            m.plan(self.target,self.chip.flash_id)

    def test_transaction(self):
        for fail in range(7):
            calls=[]
            def read(a,n,io):
                calls.append('read')
                data=self.target if 'erase' in calls else self.raw
                return bytes(n) if calls.count('read')==fail or fail==6 else data
            def erase(a):
                self.assertEqual(a,m.BASE)
                self.assertTrue(dev.window.holds(a,4096))
                self.assertFalse(dev.window.holds(a-4096,4096))
                self.assertFalse(dev.window.holds(a,512))
                calls.append('erase')
                if fail==5:
                    raise OSError()
            dev=SimpleNamespace(read_range=read,erase_sector=erase,run_app=lambda:calls.append('boot'))
            if fail:
                with self.assertRaises((ValueError,OSError)):
                    m.repair(dev,self.chip,self.raw,self.target)
                self.assertNotIn('boot',calls)
            else:
                m.repair(dev,self.chip,self.raw,self.target)
                self.assertEqual(calls,['read','read','erase','read','read','boot'])
            self.assertEqual(calls.count('erase'),int(fail not in [1,2,6]))
            self.assertIsNone(getattr(dev,'window',None))


if __name__=='__main__':
    unittest.main()
