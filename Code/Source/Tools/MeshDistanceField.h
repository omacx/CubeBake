#pragma once

#include <AzCore/Math/Aabb.h>
#include <AzCore/Math/IntersectPoint.h>
#include <AzCore/Math/IntersectSegment.h>
#include <AzCore/std/containers/vector.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace BoxImpostor
{
    // Distance magnitude comes from the closest triangle. The generalized
    // winding number supplies the sign, including for meshes with small holes.
    class MeshDistanceField
    {
    public:
        // All two-sided intersections in a finite segment, nearest first.
        // Used only during image baking; this does not construct a proxy mesh.
        size_t RayDepthLayers(AZ::Vector3 origin, AZ::Vector3 direction, float length,
            std::array<float,4>& distances) const
        {
            distances.fill(-1.f);
            if(m_nodes.empty() || length<=0.f) return 0;
            const auto segment=direction*length;
            AZStd::vector<float> hits,back;
            const AZ::Intersect::SegmentTriangleHitTester frontTest(origin,origin+segment),backTest(origin+segment,origin);
            CollectCrossings(0,origin,AZ::Vector3::CreateOne()/segment,frontTest,hits);
            CollectCrossings(0,origin+segment,-AZ::Vector3::CreateOne()/segment,backTest,back);
            for(float t:back) hits.push_back(1.f-t);
            std::sort(hits.begin(),hits.end());
            size_t count=0;float previous=-1.f;
            for(float t:hits)
            {
                const float distance=t*length;
                if(distance<0 || distance>length || (previous>=0 && distance-previous<=1e-6f)) continue;
                if(count<distances.size()) distances[count]=distance;
                ++count;previous=distance;
            }
            return count;
        }
        // Bake-time geometric ray query. No winding/volume classification or
        // grid is involved; returns the first real triangle along the segment.
        bool RayDepth(AZ::Vector3 origin, AZ::Vector3 direction, float& distance) const
        {
            if(m_nodes.empty()) return false;
            AZStd::vector<float> hits;
            const auto segment=direction*4.f;
            const AZ::Intersect::SegmentTriangleHitTester tester(origin,origin+segment);
            CollectCrossings(0,origin,AZ::Vector3::CreateOne()/segment,tester,hits);
            // Test the opposite orientation too for open/two-sided geometry.
            const AZ::Intersect::SegmentTriangleHitTester reverse(origin+segment,origin);
            AZStd::vector<float> back;
            CollectCrossings(0,origin+segment,-AZ::Vector3::CreateOne()/segment,reverse,back);
            for(float t:back) hits.push_back(1.f-t);
            if(hits.empty()) return false;
            distance = 4.f * *std::min_element(hits.begin(),hits.end());
            return true;
        }
        enum class SignMethod { CrossingParity, WindingNumber };

        struct RepairResult
        {
            size_t m_cappedLoops = 0;
            size_t m_openEdges = 0;
            bool m_watertight = false;
        };

        struct Triangle
        {
            AZ::Vector3 m_a;
            AZ::Vector3 m_b;
            AZ::Vector3 m_c;
            AZ::Vector3 m_center;
            AZ::Vector3 m_areaNormal;
        };

        void AddTriangle(AZ::Vector3 a, AZ::Vector3 b, AZ::Vector3 c)
        {
            const AZ::Vector3 areaNormal = (b - a).Cross(c - a) * 0.5f;
            if (areaNormal.GetLengthSq() > 1e-20f)
                m_triangles.push_back({a, b, c, (a + b + c) / 3.f, areaNormal});
        }

        RepairResult RepairSmallHoles(float maxDiameter)
        {
            m_closedEdges = false;
            using Edge = std::pair<size_t, size_t>;
            struct EdgeUse
            {
                size_t m_count = 0;
                int m_orientation = 0;
            };
            std::map<std::array<float, 3>, size_t> ids;
            std::map<Edge, EdgeUse> edges;
            AZStd::vector<AZ::Vector3> vertices;
            auto vertexId = [&](AZ::Vector3 point)
            {
                const auto [entry, inserted] = ids.emplace(
                    std::array<float, 3>{point.GetX(), point.GetY(), point.GetZ()}, vertices.size());
                if (inserted)
                    vertices.push_back(point);
                return entry->second;
            };
            auto addEdge = [&edges](size_t a, size_t b)
            {
                auto& use = edges[{std::min(a, b), std::max(a, b)}];
                ++use.m_count;
                use.m_orientation += a < b ? 1 : -1;
            };
            for (const Triangle& triangle : m_triangles)
            {
                const size_t a = vertexId(triangle.m_a);
                const size_t b = vertexId(triangle.m_b);
                const size_t c = vertexId(triangle.m_c);
                addEdge(a, b);
                addEdge(b, c);
                addEdge(c, a);
            }

            RepairResult result;
            std::map<size_t, size_t> boundary;
            std::map<size_t, size_t> incoming;
            bool manifoldEdges = true;
            for (const auto& [edge, use] : edges)
            {
                if (use.m_count == 1)
                {
                    ++result.m_openEdges;
                    const auto [a, b] = use.m_orientation > 0 ? edge : Edge{edge.second, edge.first};
                    const bool outgoingUnique = boundary.emplace(a, b).second;
                    const bool incomingUnique = incoming.emplace(b, a).second;
                    manifoldEdges = manifoldEdges && outgoingUnique && incomingUnique;
                }
                else if (use.m_count != 2 || use.m_orientation != 0)
                    manifoldEdges = false;
            }
            if (!manifoldEdges || edges.empty())
                return result;

            while (!boundary.empty())
            {
                AZStd::vector<size_t> loop;
                const size_t first = boundary.begin()->first;
                size_t current = first;
                do
                {
                    const auto edge = boundary.find(current);
                    if (edge == boundary.end())
                        break;
                    loop.push_back(current);
                    current = edge->second;
                    boundary.erase(edge);
                } while (current != first);

                if (current != first || !CanCap(loop, vertices, maxDiameter))
                    continue;

                // Check that fan diagonals don't coincide with existing mesh edges.
                bool clean = true;
                for (size_t i = 2; i + 1 < loop.size(); ++i)
                {
                    if (edges.contains({std::min(loop[0], loop[i]), std::max(loop[0], loop[i])}))
                    {
                        clean = false;
                        break;
                    }
                }
                if (!clean)
                    continue;
                for (size_t i = 1; i + 1 < loop.size(); ++i)
                    AddTriangle(vertices[loop[0]], vertices[loop[i + 1]], vertices[loop[i]]);
                ++result.m_cappedLoops;
                result.m_openEdges -= loop.size();
            }
            result.m_watertight = result.m_openEdges == 0;
            m_closedEdges = result.m_watertight;
            return result;
        }

        bool Build()
        {
            if (m_triangles.empty())
                return false;
            BuildNode(0, static_cast<uint32_t>(m_triangles.size()));
            return true;
        }

        float SignedDistance(AZ::Vector3 point, SignMethod* method = nullptr) const
        {
            if (method)
                *method = SignMethod::CrossingParity;
            float squaredDistance = 16.f;
            FindClosest(0, point, squaredDistance);
            if (squaredDistance < 1e-14f)
                return 0.f;

            const float distance = std::sqrt(squaredDistance);
            const AZ::Vector3 directions[] = {
                AZ::Vector3(1.f, 0.173f, 0.317f),
                AZ::Vector3(0.263f, 1.f, 0.139f),
                AZ::Vector3(0.181f, 0.293f, 1.f)
            };
            AZStd::vector<float> hits;
            const bool inside = CrossingParity(point, directions[0], hits);
            if (m_closedEdges)
                return inside ? -distance : distance;

            // A closed boundary has the same parity in both directions.
            // Check several axes on open meshes so a ray that escapes through
            // a hole cannot decide the sign by itself.
            bool agrees = CrossingParity(point, -directions[0], hits) == inside;
            for (size_t i = 1; i < 3 && agrees; ++i)
            {
                agrees = CrossingParity(point, directions[i], hits) == inside &&
                    CrossingParity(point, -directions[i], hits) == inside;
            }
            if (agrees)
                return inside ? -distance : distance;

            if (method)
                *method = SignMethod::WindingNumber;
            constexpr float halfWinding = 2.f * AZ::Constants::Pi;
            float angle = std::abs(SolidAngle(0, point, true));
            // Recheck near the inside/outside threshold without the far-node approximation.
            if (std::abs(angle - halfWinding) < 0.2f * halfWinding)
                angle = std::abs(SolidAngle(0, point, false));
            return angle > halfWinding ? -distance : distance;
        }

    private:
        static bool CanCap(const AZStd::vector<size_t>& loop, const AZStd::vector<AZ::Vector3>& vertices, float maxDiameter)
        {
            if (loop.size() < 3 || loop.size() > 64)
                return false;
            AZ::Aabb bounds = AZ::Aabb::CreateNull();
            for (size_t index : loop)
                bounds.AddPoint(vertices[index]);
            const float diameter = bounds.GetExtents().GetLength();
            if (diameter > maxDiameter || diameter < 1e-5f)
                return false;

            const AZ::Vector3 origin = vertices[loop[0]];
            AZ::Vector3 areaNormal = AZ::Vector3::CreateZero();
            for (size_t i = 1; i + 1 < loop.size(); ++i)
                areaNormal += (vertices[loop[i]] - origin).Cross(vertices[loop[i + 1]] - origin);
            if (areaNormal.GetLengthSq() < 1e-16f)
                return false;
            const AZ::Vector3 normal = areaNormal.GetNormalized();
            for (size_t i = 0; i < loop.size(); ++i)
            {
                const AZ::Vector3 a = vertices[loop[i]];
                if (std::abs(normal.Dot(a - origin)) > diameter * 0.02f)
                    return false;
                const AZ::Vector3 edge = vertices[loop[(i + 1) % loop.size()]] - a;
                for (size_t j = 0; j < loop.size(); ++j)
                {
                    if (j != i && j != (i + 1) % loop.size() &&
                        normal.Dot(edge.Cross(vertices[loop[j]] - a)) <= 1e-9f)
                        return false;
                }
            }
            return true;
        }

        struct Node
        {
            AZ::Aabb m_bounds = AZ::Aabb::CreateNull();
            AZ::Vector3 m_center = AZ::Vector3::CreateZero();
            AZ::Vector3 m_areaNormal = AZ::Vector3::CreateZero();
            float m_radiusSquared = 0.f;
            uint32_t m_first = 0;
            uint32_t m_last = 0;
            uint32_t m_left = 0;
            uint32_t m_right = 0;
        };

        uint32_t BuildNode(uint32_t first, uint32_t last)
        {
            Node node;
            node.m_first = first;
            node.m_last = last;
            AZ::Aabb centers = AZ::Aabb::CreateNull();
            float totalArea = 0.f;
            for (uint32_t index = first; index < last; ++index)
            {
                const Triangle& triangle = m_triangles[index];
                node.m_bounds.AddPoint(triangle.m_a);
                node.m_bounds.AddPoint(triangle.m_b);
                node.m_bounds.AddPoint(triangle.m_c);
                centers.AddPoint(triangle.m_center);
                const float area = triangle.m_areaNormal.GetLength();
                node.m_center += triangle.m_center * area;
                totalArea += area;
                node.m_areaNormal += triangle.m_areaNormal;
            }
            node.m_center /= totalArea;
            const auto radius = (node.m_bounds.GetMax() - node.m_center).GetMax(node.m_center - node.m_bounds.GetMin());
            node.m_radiusSquared = radius.GetLengthSq();
            const uint32_t index = static_cast<uint32_t>(m_nodes.size());
            m_nodes.push_back(node);
            if (last - first > 8)
            {
                const AZ::Vector3 extents = centers.GetExtents();
                const int axis = extents.GetX() >= extents.GetY() && extents.GetX() >= extents.GetZ() ?
                    0 : (extents.GetY() >= extents.GetZ() ? 1 : 2);
                const uint32_t middle = first + (last - first) / 2;
                std::nth_element(m_triangles.begin() + first, m_triangles.begin() + middle, m_triangles.begin() + last,
                    [axis](const Triangle& a, const Triangle& b)
                    {
                        return a.m_center.GetElement(axis) < b.m_center.GetElement(axis);
                    });
                const uint32_t left = BuildNode(first, middle);
                const uint32_t right = BuildNode(middle, last);
                m_nodes[index].m_left = left;
                m_nodes[index].m_right = right;
            }
            return index;
        }

        void FindClosest(uint32_t index, AZ::Vector3 point, float& best) const
        {
            const Node& node = m_nodes[index];
            if (node.m_bounds.GetDistanceSq(point) >= best)
                return;
            if (node.m_left != 0)
            {
                const bool leftFirst = m_nodes[node.m_left].m_bounds.GetDistanceSq(point) <
                    m_nodes[node.m_right].m_bounds.GetDistanceSq(point);
                FindClosest(leftFirst ? node.m_left : node.m_right, point, best);
                FindClosest(leftFirst ? node.m_right : node.m_left, point, best);
                return;
            }
            for (uint32_t i = node.m_first; i < node.m_last; ++i)
            {
                const Triangle& triangle = m_triangles[i];
                const auto closest = AZ::Intersect::ClosestPointTriangle(point, triangle.m_a, triangle.m_b, triangle.m_c);
                best = AZStd::min(best, (closest - point).GetLengthSq());
            }
        }

        bool CrossingParity(AZ::Vector3 point, AZ::Vector3 direction, AZStd::vector<float>& hits) const
        {
            // Both the mesh and the sample grid are in normalized capture space.
            const AZ::Vector3 segment = direction * 4.f;
            const AZ::Intersect::SegmentTriangleHitTester tester(point, point + segment);
            hits.clear();
            CollectCrossings(0, point, AZ::Vector3::CreateOne() / segment, tester, hits);
            std::sort(hits.begin(), hits.end());
            float previous = -1.f;
            bool inside = false;
            for (float t : hits)
            {
                // Adjacent triangles can report the same crossing on their shared edge.
                if (t - previous > 1e-6f)
                {
                    inside = !inside;
                    previous = t;
                }
            }
            return inside;
        }

        void CollectCrossings(uint32_t index, AZ::Vector3 point, AZ::Vector3 reciprocal,
            const AZ::Intersect::SegmentTriangleHitTester& tester, AZStd::vector<float>& hits) const
        {
            const Node& node = m_nodes[index];
            float first = 0.f;
            float last = 0.f;
            if (AZ::Intersect::IntersectRayAABB2(point, reciprocal, node.m_bounds, first, last) ==
                AZ::Intersect::ISECT_RAY_AABB_NONE || first > 1.f || last < 0.f)
                return;
            if (node.m_left != 0)
            {
                CollectCrossings(node.m_left, point, reciprocal, tester, hits);
                CollectCrossings(node.m_right, point, reciprocal, tester, hits);
                return;
            }
            for (uint32_t i = node.m_first; i < node.m_last; ++i)
            {
                const Triangle& triangle = m_triangles[i];
                AZ::Vector3 normal;
                float t = 0.f;
                if (tester.IntersectSegmentTriangle(triangle.m_a, triangle.m_b, triangle.m_c, normal, t))
                    hits.push_back(t);
            }
        }

        float SolidAngle(uint32_t index, AZ::Vector3 point, bool approximate) const
        {
            const Node& node = m_nodes[index];
            const AZ::Vector3 offset = node.m_center - point;
            const float distanceSq = offset.GetLengthSq();
            if (approximate && distanceSq > 16.f * node.m_radiusSquared)
                return node.m_areaNormal.Dot(offset) / (distanceSq * std::sqrt(distanceSq));
            if (node.m_left != 0)
                return SolidAngle(node.m_left, point, approximate) + SolidAngle(node.m_right, point, approximate);

            float angle = 0.f;
            for (uint32_t i = node.m_first; i < node.m_last; ++i)
            {
                const Triangle& triangle = m_triangles[i];
                const AZ::Vector3 a = triangle.m_a - point;
                const AZ::Vector3 b = triangle.m_b - point;
                const AZ::Vector3 c = triangle.m_c - point;
                const float la = a.GetLength(), lb = b.GetLength(), lc = c.GetLength();
                const float denominator = la * lb * lc + a.Dot(b) * lc + b.Dot(c) * la + c.Dot(a) * lb;
                angle += 2.f * std::atan2(a.Dot(b.Cross(c)), denominator);
            }
            return angle;
        }

        AZStd::vector<Triangle> m_triangles;
        AZStd::vector<Node> m_nodes;
        bool m_closedEdges = false;
    };
}
