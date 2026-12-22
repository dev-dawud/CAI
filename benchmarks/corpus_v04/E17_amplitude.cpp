#include <cassert>
#include <cmath>
#include <stdexcept>

double amplitude(double power) {
    if (power < 0) throw std::invalid_argument("negative power");
    double result = std::sqrt(power);
    if (result < 0 || result > 1) throw std::logic_error("amplitude out of range");
    return result;
}

int main() {
    assert(amplitude(0.0) == 0.0);
    assert(amplitude(0.0625) == 0.25);
    assert(amplitude(1.0) == 1.0);
    return 0;
}
