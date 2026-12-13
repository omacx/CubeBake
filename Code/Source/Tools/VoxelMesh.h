#pragma once

#include <AzCore/Math/Aabb.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/string/string.h>

namespace BoxImpostor
{
    // Mark every cell intersected by a source triangle. This works for open meshes.
    class VoxelMesh
    {
    public:
        VoxelMesh(const AZ::Aabb& bounds, int resolution)
        {
            const AZ::Vector3 extents = bounds.GetExtents();
            const float cellSize = extents.GetMaxElement() / resolution;
            m_origin = bounds.GetMin();
            for (int axis = 0; axis < 3; ++axis)
            {
                const float extent = extents.GetElement(axis);
                m_count[axis] = AZStd::clamp(static_cast<int>(ceilf(extent / cellSize)), 1, resolution);
                m_step.SetElement(axis, extent > 0.f ? extent / m_count[axis] : cellSize);
                if (extent == 0.f)
                    m_origin.SetElement(axis, m_origin.GetElement(axis) - cellSize * 0.5f);
            }
            m_cells.resize(m_count[0] * m_count[1] * m_count[2], false);
        }

        void AddTriangle(AZ::Vector3 a, AZ::Vector3 b, AZ::Vector3 c)
        {
            a = (a - m_origin) / m_step;
            b = (b - m_origin) / m_step;
            c = (c - m_origin) / m_step;
            const AZ::Vector3 edges[] = {b - a, c - b, a - c};
            const AZ::Vector3 axes[] = {AZ::Vector3::CreateAxisX(), AZ::Vector3::CreateAxisY(), AZ::Vector3::CreateAxisZ()};
            struct Projection
            {
                AZ::Vector3 m_axis;
                float m_min;
                float m_max;
            };
            Projection projections[10];
            size_t next = 0;
            auto addAxis = [&](AZ::Vector3 axis)
            {
                const float pa = a.Dot(axis);
                const float pb = b.Dot(axis);
                const float pc = c.Dot(axis);
                const float radius = axis.GetAbs().Dot(AZ::Vector3(0.50001f));
                projections[next++] = {axis, AZStd::min(pa, AZStd::min(pb, pc)) - radius,
                    AZStd::max(pa, AZStd::max(pb, pc)) + radius};
            };
            addAxis(edges[0].Cross(edges[1]));
            for (const auto& edge : edges)
                for (const auto& axis : axes)
                    addAxis(edge.Cross(axis));

            int first[3], last[3];
            for (int axis = 0; axis < 3; ++axis)
            {
                const float low = AZStd::min(a.GetElement(axis), AZStd::min(b.GetElement(axis), c.GetElement(axis)));
                const float high = AZStd::max(a.GetElement(axis), AZStd::max(b.GetElement(axis), c.GetElement(axis)));
                first[axis] = AZStd::clamp(static_cast<int>(floorf(low - 0.00001f)), 0, m_count[axis] - 1);
                last[axis] = AZStd::clamp(static_cast<int>(floorf(high + 0.00001f)), 0, m_count[axis] - 1);
            }
            for (int z = first[2]; z <= last[2]; ++z)
            for (int y = first[1]; y <= last[1]; ++y)
            for (int x = first[0]; x <= last[0]; ++x)
            {
                const int index = Index(x, y, z);
                if (m_cells[index])
                    continue;
                const AZ::Vector3 center(x + 0.5f, y + 0.5f, z + 0.5f);
                m_cells[index] = AZStd::all_of(AZStd::begin(projections), AZStd::end(projections), [&](const Projection& plane)
                {
                    const float projection = center.Dot(plane.m_axis);
                    return projection >= plane.m_min && projection <= plane.m_max;
                });
            }
        }

        void WriteObj(AZStd::string& vertices, AZStd::string& faces, bool importReadsRootTransform) const
        {
            size_t vertex = 1;
            for (int axis = 0; axis < 3; ++axis)
            {
                const int u = (axis + 1) % 3;
                const int v = (axis + 2) % 3;
                const int width = m_count[u];
                const int height = m_count[v];
                AZStd::vector<bool> exposed(width * height);
                for (int sign : {-1, 1})
                for (int slice = 0; slice < m_count[axis]; ++slice)
                {
                    int cell[3];
                    for (int j = 0; j < height; ++j)
                    for (int i = 0; i < width; ++i)
                    {
                        cell[u] = i;
                        cell[v] = j;
                        cell[axis] = slice;
                        const bool occupied = m_cells[Index(cell[0], cell[1], cell[2])];
                        cell[axis] += sign;
                        const bool boundary = cell[axis] < 0 || cell[axis] >= m_count[axis];
                        exposed[j * width + i] = occupied && (boundary || !m_cells[Index(cell[0], cell[1], cell[2])]);
                    }

                    // Merge exposed cells in this slice into coplanar rectangles.
                    for (int j = 0; j < height; ++j)
                    for (int i = 0; i < width; ++i)
                    {
                        if (!exposed[j * width + i])
                            continue;
                        int endU = i + 1;
                        while (endU < width && exposed[j * width + endU])
                            ++endU;
                        int endV = j + 1;
                        while (endV < height && AZStd::all_of(exposed.begin() + endV * width + i,
                            exposed.begin() + endV * width + endU, [](bool value) { return value; }))
                            ++endV;
                        for (int row = j; row < endV; ++row)
                            AZStd::fill(exposed.begin() + row * width + i, exposed.begin() + row * width + endU, false);

                        const int corners[][2] = {{i, j}, {endU, j}, {endU, endV}, {i, endV}};
                        for (const auto& corner : corners)
                        {
                            AZ::Vector3 point = m_origin;
                            point.SetElement(axis, point.GetElement(axis) + (slice + (sign > 0)) * m_step.GetElement(axis));
                            point.SetElement(u, point.GetElement(u) + corner[0] * m_step.GetElement(u));
                            point.SetElement(v, point.GetElement(v) + corner[1] * m_step.GetElement(v));
                            // SceneAPI applies this rotation to OBJ positions when reading the root transform.
                            // The rotation is its own inverse, so pre-rotate to preserve the source coordinates.
                            if (importReadsRootTransform)
                                point = AZ::Vector3(-point.GetX(), point.GetZ(), point.GetY());
                            vertices += AZStd::string::format("v %.9g %.9g %.9g\n", point.GetX(), point.GetY(), point.GetZ());
                        }
                        const size_t second = vertex + (sign > 0 ? 1 : 3);
                        const size_t fourth = vertex + (sign > 0 ? 3 : 1);
                        faces += AZStd::string::format("f %zu %zu %zu\nf %zu %zu %zu\n",
                            vertex, second, vertex + 2, vertex, vertex + 2, fourth);
                        vertex += 4;
                    }
                }
            }
        }

    private:
        int Index(int x, int y, int z) const { return (z * m_count[1] + y) * m_count[0] + x; }
        int m_count[3];
        AZ::Vector3 m_origin;
        AZ::Vector3 m_step;
        AZStd::vector<bool> m_cells;
    };
}
