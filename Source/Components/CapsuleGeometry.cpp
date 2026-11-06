#include "CapsuleGeometry.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
using V = Vector3;
using T = ColliderComponent::Triangle;
float Dot(V a, V b) {
    return V::Dot(a, b);
}
V ClosestSegment(V p, V a, V b) {
    V d = b - a;
    float n = Dot(d, d);
    return a + d * (n > 1e-12f ? (std::clamp)(Dot(p - a, d) / n, 0.f, 1.f) : 0.f);
}
void SegmentPair(V a, V b, V c, V d, V& p, V& q) {
    V u = b - a, v = d - c, w = a - c;
    float aa = Dot(u, u), bb = Dot(u, v), cc = Dot(v, v), dd = Dot(u, w), ee = Dot(v, w);
    float s = 0, t = 0;
    if (aa < 1e-12f) {
        q = ClosestSegment(a, c, d);
        p = a;
        return;
    }
    if (cc < 1e-12f) {
        p = ClosestSegment(c, a, b);
        q = c;
        return;
    }
    const float den = aa * cc - bb * bb;
    if (den > 1e-12f)
        s = (std::clamp)((bb * ee - cc * dd) / den, 0.f, 1.f);
    t = (bb * s + ee) / cc;
    if (t < 0) {
        t = 0;
        s = (std::clamp)(-dd / aa, 0.f, 1.f);
    }
    if (t > 1) {
        t = 1;
        s = (std::clamp)((bb - dd) / aa, 0.f, 1.f);
    }
    p = a + u * s;
    q = c + v * t;
}
V ClosestTriangle(V p, const T& t) {
    V ab = t[1] - t[0], ac = t[2] - t[0], ap = p - t[0];
    float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return t[0];
    V bp = p - t[1];
    float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return t[1];
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
        return t[0] + ab * (d1 / (d1 - d3));
    V cp = p - t[2];
    float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return t[2];
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
        return t[0] + ac * (d2 / (d2 - d6));
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0)
        return t[1] + (t[2] - t[1]) * ((d4 - d3) / (d4 - d3 + d5 - d6));
    float inverse = 1 / (va + vb + vc);
    return t[0] + ab * (vb * inverse) + ac * (vc * inverse);
}
CapsuleGeometry::Contact Make(V p, V q, float radius, V fallback = {0, 1, 0}) {
    V delta = p - q;
    float distance = delta.Length();
    if (distance > 1e-7f)
        delta = delta / distance;
    else {
        delta = fallback;
        delta.Normalize();
    }
    return {delta, q, distance - radius};
}
CapsuleGeometry::Contact TriangleDistance(const CapsuleGeometry::Capsule& c, const T& t) {
    V normal = Cross(t[1] - t[0], t[2] - t[0]);
    if (normal.Length() < 1e-8f)
        return {{0, 1, 0}, {}, (std::numeric_limits<float>::max)()};
    normal.Normalize();
    V middle = (c.a + c.b) * .5f;
    if (Dot(normal, middle - t[0]) < 0)
        normal = normal * -1.f;
    V p = c.a, q = ClosestTriangle(c.a, t);
    float best = Dot(p - q, p - q);
    const auto consider = [&](V a, V b) {
        float n = Dot(a - b, a - b);
        if (n < best) {
            best = n;
            p = a;
            q = b;
        }
    };
    consider(c.b, ClosestTriangle(c.b, t));
    for (int i = 0; i < 3; ++i) {
        V a, b;
        SegmentPair(c.a, c.b, t[i], t[(i + 1) % 3], a, b);
        consider(a, b);
    }
    const float den = Dot(normal, c.b - c.a);
    if (std::abs(den) > 1e-9f) {
        float u = Dot(normal, t[0] - c.a) / den;
        if (u >= 0 && u <= 1) {
            V a = c.a + (c.b - c.a) * u, b = ClosestTriangle(a, t);
            consider(a, b);
        }
    }
    return Make(p, q, c.radius, normal);
}
CapsuleGeometry::Contact BoxDistance(const CapsuleGeometry::Capsule& c,
                                     const ColliderComponent::WorldBox& box) {
    const auto closest = [&](V p) {
        V result = box.center, d = p - box.center;
        const float e[] = {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z};
        for (int i = 0; i < 3; ++i)
            result = result + box.axes[i] * (std::clamp)(Dot(d, box.axes[i]), -e[i], e[i]);
        return result;
    };
    const auto point = [&](float t) { return c.a + (c.b - c.a) * t; };
    float lo = 0, hi = 1;
    for (int i = 0; i < 40; ++i) {
        float a = (2 * lo + hi) / 3, b = (lo + 2 * hi) / 3;
        V p = point(a), q = point(b);
        if (Dot(p - closest(p), p - closest(p)) < Dot(q - closest(q), q - closest(q)))
            hi = b;
        else
            lo = a;
    }
    V p = point((lo + hi) * .5f), q = closest(p);
    auto result = Make(p, q, c.radius);
    if ((p - q).Length() < 1e-6f) {
        float depth = (std::numeric_limits<float>::max)();
        V outward{0, 1, 0};
        const float e[] = {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z};
        for (int i = 0; i < 3; ++i)
            for (float sign : {-1.f, 1.f}) {
                V n = box.axes[i] * sign;
                float exit =
                    Dot(box.center, n) + e[i] - (std::min)(Dot(c.a, n), Dot(c.b, n)) + c.radius;
                if (exit < depth) {
                    depth = exit;
                    outward = n;
                }
            }
        result.normal = outward;
        result.separation = -depth;
        result.point = p - outward * depth;
    }
    return result;
}
CapsuleGeometry::Contact ConvexDistance(const CapsuleGeometry::Capsule& c,
                                        const ColliderComponent& obstacle) {
    if (obstacle.GetColliderType() == ColliderComponent::ColliderType::Sphere) {
        auto s = obstacle.GetWorldSphere();
        auto hit = Make(ClosestSegment(s.center, c.a, c.b), s.center, c.radius + s.radius);
        hit.point = hit.point + hit.normal * s.radius;
        return hit;
    }
    if (obstacle.GetColliderType() == ColliderComponent::ColliderType::Capsule) {
        auto s = obstacle.GetWorldCapsule();
        V p, q;
        SegmentPair(c.a, c.b, s.a, s.b, p, q);
        auto hit = Make(p, q, c.radius + s.radius);
        hit.point = hit.point + hit.normal * s.radius;
        return hit;
    }
    return BoxDistance(c, obstacle.GetWorldBox());
}
template <class Distance>
bool Advance(const CapsuleGeometry::Capsule& capsule, V displacement, float skin, Distance distance,
             CapsuleGeometry::CastHit& hit) {
    float t = 0;
    const float length = displacement.Length();
    for (int i = 0; i < 48; ++i) {
        auto c = capsule;
        c.a = c.a + displacement * t;
        c.b = c.b + displacement * t;
        auto contact = distance(c);
        float closing = -Dot(displacement, contact.normal);
        if (contact.separation < -1e-5f && t == 0) {
            static_cast<CapsuleGeometry::Contact&>(hit) = contact;
            hit.fraction = 0;
            hit.startedOverlapping = true;
            return true;
        }
        if (closing <= 1e-7f)
            return false;
        if (contact.separation <= skin + 1e-5f) {
            static_cast<CapsuleGeometry::Contact&>(hit) = contact;
            hit.fraction = t;
            return true;
        }
        float increment = (contact.separation - skin) / closing;
        if (!std::isfinite(increment) || increment < 0)
            return false;
        t += (std::max)(increment, 1e-7f / (std::max)(length, 1.f));
        if (t > 1)
            return false;
    }
    return false;
}
} // namespace
namespace CapsuleGeometry {
bool Valid(const Capsule& c) {
    const auto finite = [](V v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    return finite(c.a) && finite(c.b) && std::isfinite(c.radius) && c.radius > 0;
}
ColliderComponent::WorldAabb Bounds(const Capsule& c, float margin) {
    float r = c.radius + margin;
    return {
        {(std::min)(c.a.x, c.b.x) - r, (std::min)(c.a.y, c.b.y) - r, (std::min)(c.a.z, c.b.z) - r},
        {(std::max)(c.a.x, c.b.x) + r, (std::max)(c.a.y, c.b.y) + r, (std::max)(c.a.z, c.b.z) + r}};
}
bool Distance(const Capsule& c, const ColliderComponent& obstacle, Contact& contact) {
    if (!Valid(c))
        return false;
    if (obstacle.GetColliderType() != ColliderComponent::ColliderType::Mesh) {
        contact = ConvexDistance(c, obstacle);
        return true;
    }
    std::vector<ColliderComponent::Triangle> triangles;
    obstacle.QueryMeshTriangles(Bounds(c, .001f), triangles);
    bool found = false;
    float best = (std::numeric_limits<float>::max)();
    for (const auto& triangle : triangles) {
        auto hit = TriangleDistance(c, triangle);
        if (hit.separation < best) {
            best = hit.separation;
            contact = hit;
            found = true;
        }
    }
    return found;
}
std::vector<Contact> Contacts(const Capsule& c, const ColliderComponent& obstacle, float margin) {
    std::vector<Contact> result;
    if (!Valid(c))
        return result;
    const auto add = [&](Contact contact) {
        if (contact.separation > margin)
            return;
        for (auto& old : result)
            if (Dot(old.normal, contact.normal) > .999f) {
                if (contact.separation < old.separation)
                    old = contact;
                return;
            }
        result.push_back(contact);
    };
    if (obstacle.GetColliderType() != ColliderComponent::ColliderType::Mesh)
        add(ConvexDistance(c, obstacle));
    else {
        std::vector<T> triangles;
        obstacle.QueryMeshTriangles(Bounds(c, margin), triangles);
        for (const auto& t : triangles)
            add(TriangleDistance(c, t));
    }
    return result;
}
bool Cast(const Capsule& c, const ColliderComponent& obstacle, const V& displacement, float skin,
          CastHit& hit) {
    if (!Valid(c) || !std::isfinite(skin) || skin < 0)
        return false;
    hit = {};
    if (obstacle.GetColliderType() != ColliderComponent::ColliderType::Mesh)
        return Advance(
            c, displacement, skin, [&](const Capsule& x) { return ConvexDistance(x, obstacle); },
            hit);
    auto end = c;
    end.a = end.a + displacement;
    end.b = end.b + displacement;
    auto bounds = Bounds(c, skin), other = Bounds(end, skin);
    bounds.minimum = {(std::min)(bounds.minimum.x, other.minimum.x),
                      (std::min)(bounds.minimum.y, other.minimum.y),
                      (std::min)(bounds.minimum.z, other.minimum.z)};
    bounds.maximum = {(std::max)(bounds.maximum.x, other.maximum.x),
                      (std::max)(bounds.maximum.y, other.maximum.y),
                      (std::max)(bounds.maximum.z, other.maximum.z)};
    std::vector<T> triangles;
    obstacle.QueryMeshTriangles(bounds, triangles);
    bool found = false;
    for (const auto& triangle : triangles) {
        CastHit candidate;
        if (Advance(
                c, displacement, skin,
                [&](const Capsule& x) { return TriangleDistance(x, triangle); }, candidate) &&
            (!found || candidate.fraction < hit.fraction)) {
            hit = candidate;
            found = true;
        }
    }
    return found;
}
bool Raycast(const Capsule& c, const V& origin, const V& direction, float maximumDistance,
             float& distance, V& normal) {
    if (!Valid(c))
        return false;
    if ((origin - ClosestSegment(origin, c.a, c.b)).Length() <= c.radius) {
        distance = 0;
        normal = direction * -1.f;
        return true;
    }
    // A point swept against the capsule uses the same continuous-distance solver.
    Capsule point{origin, origin, 1e-6f};
    // Use direct segment distance to support arbitrary query capsule axes.
    CastHit hit;
    if (!Advance(
            point, direction * maximumDistance, 0,
            [&](const Capsule& x) { return Make(x.a, ClosestSegment(x.a, c.a, c.b), c.radius); },
            hit))
        return false;
    distance = hit.fraction * maximumDistance;
    normal = hit.normal;
    return true;
}
} // namespace CapsuleGeometry
