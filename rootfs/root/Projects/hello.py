# Jalankan dengan F5 di Code, atau: python hello.py
def fib(n):
    a, b = 0, 1
    for _ in range(n):
        yield a
        a, b = b, a + b

print("Fibonacci:", list(fib(15)))
