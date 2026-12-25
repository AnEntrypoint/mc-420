import time

import numpy as np


class Evolution:
    def __init__(self, start, spread, seed, population=None):
        n = len(start)
        self.random = np.random.default_rng(seed)
        self.n, self.mean, self.step = n, np.array(start, float), float(spread)
        self.size = population or 4 + int(3 * np.log(n))
        keep = self.size // 2
        w = np.log(keep + 0.5) - np.log(np.arange(1, keep + 1))
        self.weights = w / w.sum()
        self.keep, self.mass = keep, 1 / (self.weights ** 2).sum()
        self.c_step = (self.mass + 2) / (n + self.mass + 5)
        self.damp = 1 + 2 * max(0.0, np.sqrt((self.mass - 1) / (n + 1)) - 1) + self.c_step
        self.c_path = (4 + self.mass / n) / (n + 4 + 2 * self.mass / n)
        self.c_one = 2 / ((n + 1.3) ** 2 + self.mass)
        self.c_many = min(1 - self.c_one, 2 * (self.mass - 2 + 1 / self.mass) / ((n + 2) ** 2 + self.mass))
        self.usual = np.sqrt(n) * (1 - 1 / (4 * n) + 1 / (21 * n * n))
        self.shape, self.step_path, self.path = np.eye(n), np.zeros(n), np.zeros(n)
        self.turn = 0

    def ask(self):
        self.shape = (self.shape + self.shape.T) / 2
        values, self.axes = np.linalg.eigh(self.shape)
        self.lengths = np.sqrt(np.maximum(values, 1e-14))
        self.tried = self.mean + self.step * self.random.standard_normal((self.size, self.n)) * self.lengths @ self.axes.T
        return self.tried

    def tell(self, costs):
        self.turn += 1
        best = self.tried[np.argsort(costs)[: self.keep]]
        before, self.mean = self.mean, self.weights @ best
        moved = (self.mean - before) / self.step
        white = self.axes @ ((self.axes.T @ moved) / self.lengths)
        self.step_path = (1 - self.c_step) * self.step_path + np.sqrt(self.c_step * (2 - self.c_step) * self.mass) * white
        size = np.linalg.norm(self.step_path)
        going = size / np.sqrt(1 - (1 - self.c_step) ** (2 * self.turn)) < (1.4 + 2 / (self.n + 1)) * self.usual
        self.path = (1 - self.c_path) * self.path + going * np.sqrt(self.c_path * (2 - self.c_path) * self.mass) * moved
        away = (best - before) / self.step
        self.shape = ((1 - self.c_one - self.c_many) * self.shape
                      + self.c_one * (np.outer(self.path, self.path) + (not going) * self.c_path * (2 - self.c_path) * self.shape)
                      + self.c_many * (away.T * self.weights) @ away)
        self.step = min(0.5, self.step * np.exp(self.c_step / self.damp * (size / self.usual - 1)))


def inside(x):
    return np.clip(x, 0.0, 1.0)


def evolve(cost, start, spread, seconds, seed, population=None, still=60):
    search = Evolution(start, spread, seed, population)
    best, best_cost, since, asked = inside(np.array(start, float)), np.inf, 0, 0
    until = time.monotonic() + seconds
    while time.monotonic() < until and search.step > 0.004 and since < still:
        tried = search.ask()
        costs = []
        for x in tried:
            costs.append(cost(inside(x)) + 20.0 * float(((x - inside(x)) ** 2).sum()))
            asked += 1
        search.tell(np.array(costs))
        k = int(np.argmin(costs))
        since += 1
        if costs[k] < best_cost - 0.01:
            since = 0
        if costs[k] < best_cost:
            best, best_cost = inside(tried[k]), costs[k]
    return best, best_cost, asked
