#include "ExplosionSystem.h"

#include <algorithm>

namespace ExplosionSystem {
namespace {
std::vector<Blast>& Blasts() {
    static std::vector<Blast> blasts;
    return blasts;
}
uint64_t nextId = 1;
} // namespace

uint64_t Add(const Vector3& position, float scale) {
    Blast blast;
    blast.id = nextId++;
    blast.position = position;
    blast.scale = scale;
    Blasts().push_back(blast);
    return blast.id;
}

void Update(uint64_t id, const Vector3& position, float age) {
    for (Blast& blast : Blasts()) {
        if (blast.id == id) {
            blast.position = position;
            blast.age = age;
            return;
        }
    }
}

void Remove(uint64_t id) {
    auto& blasts = Blasts();
    blasts.erase(std::remove_if(blasts.begin(), blasts.end(),
                                [id](const Blast& blast) { return blast.id == id; }),
                 blasts.end());
}

const std::vector<Blast>& GetBlasts() {
    return Blasts();
}

} // namespace ExplosionSystem
