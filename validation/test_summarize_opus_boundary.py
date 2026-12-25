import copy
import unittest
from summarize_opus_boundary import ORDER, WORKLOADS, summarize


def fixture():
    return dict(state='HYBRID_OPUS_BOUNDARY_BENCHMARK_PASS', production_deploy=False,
                pids_max_delta=0, source_commit='a' * 40, native_image_sha256='b' * 64,
                workloads=6, samples=[dict(backend=backend, channels=c, chunk_bytes=k,
                frames=128, packet_bytes=512, digest='c' * 16,
                elapsed_us=128.0 if backend == 'managed' else 64.0,
                managed_allocated_bytes=0) for c, k in sorted(WORKLOADS) for backend in ORDER])


class SummaryTests(unittest.TestCase):
    def test_six_workloads(self):
        result = summarize(fixture())
        self.assertEqual(len(result['results']), 6)
        self.assertFalse(result['production_claim'])
        for row in result['results']:
            self.assertEqual(row['native_to_managed_median_ratio'], 0.5)
            self.assertEqual(row['managed_us_per_frame'], [1.0, 1.0])
            self.assertEqual(row['native_us_per_frame'], [0.5, 0.5])

    def test_invalid_receipts(self):
        cases = [('digest', 'd' * 16), ('backend', 'native'), ('frames', 127),
                 ('elapsed_us', float('nan')), ('elapsed_us', 0), ('managed_allocated_bytes', -1),
                 ('chunk_bytes', 999), ('packet_bytes', 0)]
        for key, value in cases:
            receipt = fixture()
            receipt['samples'][0][key] = value
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                summarize(receipt)

    def test_invalid_scope(self):
        for key, value in [('production_deploy', True), ('pids_max_delta', 1), ('state', 'UNKNOWN'),
                           ('source_commit', 'bad'), ('workloads', 5)]:
            receipt = fixture()
            receipt[key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                summarize(receipt)

    def test_missing_and_duplicate_sample(self):
        receipt = fixture()
        receipt['samples'].pop()
        with self.assertRaises(ValueError):
            summarize(receipt)
        receipt = fixture()
        receipt['samples'][-1] = copy.deepcopy(receipt['samples'][0])
        with self.assertRaises(ValueError):
            summarize(receipt)


if __name__ == '__main__':
    unittest.main()
