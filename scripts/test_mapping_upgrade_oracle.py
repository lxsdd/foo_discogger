from dataclasses import replace
import json
from pathlib import Path
import tempfile
import unittest
from mapping_upgrade_oracle import *

BASE = (
    Row('cccccccc-1111-2222-3333-444444444444','TITLE','%TRACK_TITLE%',('1','0','0','0','0','0')),
    Row('cccccccc-1111-2222-3333-555555555555','DISCOGS_RELEASE_ID','%RELEASE_ID%',('1','0','0','0','1','0')),
    Row('cccccccc-1111-2222-3333-666666666666','ARTIST','%ARTIST%',('1','1','0','0','0','1')),
)
OLD, NEW = 'a'*64, 'b'*64

class OracleTests(unittest.TestCase):
    def evidence(self):
        return UpgradeEvidence(encode(BASE), OLD, NEW)

    def test_complete_ordered_sequence(self):
        e = self.evidence()
        self.assertEqual(decode(e.fixture_bytes()), CUSTOM)
        self.assertEqual(e.expected, BASE + CUSTOM)
        for s,h in zip(STAGES,(OLD,OLD,NEW,NEW)):
            e.observe(s,h,encode(e.expected))
        self.assertTrue(e.complete())

    def test_json_presentation_not_semantics(self):
        rows = [r.as_json() for r in BASE]
        rows[0]['guid'] = rows[0]['guid'].upper()
        data = json.dumps(rows,sort_keys=True,indent=2).encode('utf-8')
        self.assertEqual(decode(b'\xef\xbb\xbf'+data),BASE)

    def test_bad_json_and_flags(self):
        rows = [r.as_json() for r in BASE]
        corrupt = [b'',b'{}',b'[]',b'[' + b' '*MAX_BYTES,b'\xff',b'[[[[[',
                   b'[{"guid":"x","guid":"y"}]', b'[null]']
        for k,v in [('guid','0'*36),('guid','00000000-0000-0000-0000-000000000000'),('name',' '),('name','x\x00y'),('name','a'*1025),('script','x\0y'),('script','x'*(MAX_SCRIPT+1)),('script','\ud800'),('update',True),('write','2'),('multivalue',1),('extra','1')]:
            changed = [dict(rows[0], **{k:v}),*rows[1:]]
            corrupt.append(json.dumps(changed).encode())
        missing = dict(rows[0]); del missing['script']
        corrupt += [json.dumps([missing]).encode(),json.dumps([rows[0],dict(rows[0],guid=rows[0]['guid'].upper())]).encode()]
        for raw in corrupt:
            with self.subTest(raw=raw[:90]):
                with self.assertRaises(EvidenceError): decode(raw)

    def test_each_field_and_each_stage_fails_closed(self):
        for index,stage in enumerate(STAGES):
            for label in ('reset','drop','duplicate','reorder','guid','name','script',*FLAGS):
                e = self.evidence()
                for i in range(index): e.observe(STAGES[i],e.hashes[i],encode(e.expected))
                rows = list(e.expected)
                if label=='reset': rows=list(BASE)
                elif label=='drop': rows.pop()
                elif label=='duplicate': rows[-1]=rows[-2]
                elif label=='reorder': rows[-1],rows[-2]=rows[-2],rows[-1]
                elif label=='guid': rows[-1]=replace(rows[-1],guid='aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa')
                elif label=='name': rows[-1]=replace(rows[-1],name='WRONG')
                elif label=='script': rows[-1]=replace(rows[-1],script='wrong')
                else:
                    f=list(rows[-1].flags); n=FLAGS.index(label); f[n]='1' if f[n]=='0' else '0'; rows[-1]=replace(rows[-1],flags=tuple(f))
                raw=json.dumps([r.as_json() for r in rows]).encode()
                with self.subTest(stage=stage,mutation=label):
                    with self.assertRaises(EvidenceError): e.observe(stage,e.hashes[index],raw)
                    self.assertEqual(e.count,index)
                    with self.assertRaises(EvidenceError): e.complete()

    def test_identity_and_missing_stages(self):
        with self.assertRaises(EvidenceError): UpgradeEvidence(encode(BASE),OLD,OLD)
        with self.assertRaises(EvidenceError): UpgradeEvidence(encode(BASE),'wrong',NEW)
        with self.assertRaises(EvidenceError): UpgradeEvidence(encode(BASE+CUSTOM),OLD,NEW)
        e=self.evidence(); raw=encode(e.expected)
        with self.assertRaises(EvidenceError): e.observe(STAGES[1],OLD,raw)
        with self.assertRaises(EvidenceError): e.observe(STAGES[0],NEW,raw)
        e.observe(STAGES[0],OLD,raw)
        with self.assertRaises(EvidenceError): e.observe(STAGES[0],OLD,raw)
        with self.assertRaises(EvidenceError): e.complete()

    def test_export_location_and_size(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d).resolve(); p=root/'proof.tm'; p.write_bytes(encode(BASE))
            self.assertEqual(read_export(p,root),encode(BASE))
            child=root/'child'; child.mkdir(); q=child/'proof.tm'; q.write_bytes(b'[]')
            with self.assertRaises(EvidenceError): read_export(q,root)
            with self.assertRaises(EvidenceError): read_export(Path('proof.tm'),root)
            with self.assertRaises(EvidenceError): read_export(root/'missing.tm',root)
            p.write_bytes(b'x'*(MAX_BYTES+1))
            with self.assertRaises(EvidenceError): read_export(p,root)

if __name__ == '__main__': unittest.main(verbosity=2)
