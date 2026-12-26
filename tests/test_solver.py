"""The solver is trusted, so check it against brute force."""
import itertools
import random
import unittest

from rpp.prover import TRUE, add, le, num, prove

NAMES = ["x", "y", "z"]
POINTS = [dict(zip(NAMES, p)) for p in itertools.product(range(4), repeat=3)]


def holds(f, point):
    if f[0] == "le":
        return sum(v * (point[k] if k else 1) for k, v in f[1].items()) <= 0
    return (all if f[0] == "and" else any)(holds(part, point) for part in f[1:])


def formula(rng, depth):
    if depth and rng.random() < .4:
        parts = [formula(rng, depth - 1) for _ in range(rng.randint(1, 3))]
        return (rng.choice(["and", "or"]), *parts)
    term = num(rng.randint(-5, 5))
    for name in rng.sample(NAMES, rng.randint(0, 3)):
        term = add(term, {name: rng.choice([1, -1, 2, -3])})
    if rng.random() < .3:
        return ("and", ("le", term), ("le", add({}, term, -1)))
    return ("le", term)


class SolverTests(unittest.TestCase):
    def test_never_proves_something_false(self):
        rng = random.Random(3)
        bounds = [f for n in NAMES for f in (le(num(0), {n: 1}), le({n: 1}, num(3)))]
        proven = 0
        for _ in range(600):
            facts = bounds + [formula(rng, 2) for _ in range(rng.randint(0, 4))]
            path = formula(rng, 1) if rng.random() < .5 else TRUE
            goal = formula(rng, 2)
            if prove(facts, goal, path):
                proven += 1
                for point in POINTS:
                    if all(holds(f, point) for f in facts + [path]):
                        self.assertTrue(holds(goal, point), (point, goal, facts))
        self.assertGreater(proven, 100)


if __name__ == "__main__":
    unittest.main()
