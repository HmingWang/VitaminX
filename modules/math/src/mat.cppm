// ============================================================================
// 模块分区：vx.math:mat（列主序矩阵与投影变换）
// 功能：提供列主序 Mat3/Mat4（cols[列][行]），适配 Vulkan [0, 1] 深度范围，
//       涵盖平移/缩放/旋转构造、右手 look_at_rh 与标准/反向 Z 透视及正交投影。
// 核心接口：
//   Mat3（identity/zero/from_diagonal/transpose/determinant/inverse）
//   Mat4（translation/scale/rotation_*/look_at_rh/perspective_rh_zo*/ortho_rh_zo）
//   transform_point(), transform_vector(), upper_left_mat3(), approx_eq()
// 用法：
//   import vx.math;
//   using namespace vx::math;
//   Mat4 model = Mat4::translation({0, 1, 0}) * Mat4::rotation_y(to_radians(45.0f));
//   Mat4 proj = Mat4::perspective_rh_zo_reversed(to_radians(60.0f), 1.777f, 0.1f, 500.0f);
// ============================================================================
export module vx.math:mat;

import std;
import vx.core;
import :scalar;
import :vec;

export namespace vx::math {

// 列主序 3x3 矩阵：存储布局为 cols[列][行]
struct Mat3 {
    Vec3 cols[3]{
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
    };

    constexpr Mat3() noexcept = default;
    constexpr Mat3(Vec3 c0, Vec3 c1, Vec3 c2) noexcept : cols{c0, c1, c2} {}

    static constexpr Mat3 identity() noexcept { return {}; }
    static constexpr Mat3 zero() noexcept { return {Vec3::zero(), Vec3::zero(), Vec3::zero()}; }
    static constexpr Mat3 from_diagonal(Vec3 d) noexcept {
        return {{d.x, 0.0f, 0.0f}, {0.0f, d.y, 0.0f}, {0.0f, 0.0f, d.z}};
    }

    constexpr Vec3& operator[](usize col) noexcept { return cols[col]; }
    constexpr const Vec3& operator[](usize col) const noexcept { return cols[col]; }
    f32* data() noexcept { return &cols[0].x; }
    const f32* data() const noexcept { return &cols[0].x; }

    constexpr Vec3 operator*(Vec3 v) const noexcept {
        return cols[0] * v.x + cols[1] * v.y + cols[2] * v.z;
    }

    constexpr Mat3 operator*(const Mat3& rhs) const noexcept {
        return {
            (*this) * rhs.cols[0],
            (*this) * rhs.cols[1],
            (*this) * rhs.cols[2],
        };
    }

    constexpr Mat3 transpose() const noexcept {
        return {
            {cols[0].x, cols[1].x, cols[2].x},
            {cols[0].y, cols[1].y, cols[2].y},
            {cols[0].z, cols[1].z, cols[2].z},
        };
    }

    constexpr f32 determinant() const noexcept {
        return dot(cols[0], cross(cols[1], cols[2]));
    }

    Result<Mat3> inverse() const {
        const f64 det = static_cast<f64>(determinant());
        if (std::abs(det) <= kEpsilon64) {
            return err(ErrorCode::InvalidArgument, "Mat3 is singular and cannot be inverted");
        }
        const f32 inv_det = static_cast<f32>(1.0 / det);
        const Vec3 r0 = cross(cols[1], cols[2]) * inv_det;
        const Vec3 r1 = cross(cols[2], cols[0]) * inv_det;
        const Vec3 r2 = cross(cols[0], cols[1]) * inv_det;
        return Mat3{
            {r0.x, r1.x, r2.x},
            {r0.y, r1.y, r2.y},
            {r0.z, r1.z, r2.z},
        };
    }

    constexpr bool operator==(const Mat3&) const noexcept = default;
};

// 列主序 4x4 矩阵：存储布局为 cols[列][行]
struct Mat4 {
    Vec4 cols[4]{
        {1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };

    constexpr Mat4() noexcept = default;
    constexpr Mat4(Vec4 c0, Vec4 c1, Vec4 c2, Vec4 c3) noexcept : cols{c0, c1, c2, c3} {}

    static constexpr Mat4 identity() noexcept { return {}; }
    static constexpr Mat4 zero() noexcept {
        return {Vec4::zero(), Vec4::zero(), Vec4::zero(), Vec4::zero()};
    }

    static constexpr Mat4 translation(Vec3 t) noexcept {
        return {
            {1.0f, 0.0f, 0.0f, 0.0f},
            {0.0f, 1.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 1.0f, 0.0f},
            {t.x, t.y, t.z, 1.0f},
        };
    }

    static constexpr Mat4 scale(Vec3 s) noexcept {
        return {
            {s.x, 0.0f, 0.0f, 0.0f},
            {0.0f, s.y, 0.0f, 0.0f},
            {0.0f, 0.0f, s.z, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static Mat4 rotation_x(f32 radians) noexcept {
        const f32 c = std::cos(radians);
        const f32 s = std::sin(radians);
        return {
            {1.0f, 0.0f, 0.0f, 0.0f},
            {0.0f, c, s, 0.0f},
            {0.0f, -s, c, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static Mat4 rotation_y(f32 radians) noexcept {
        const f32 c = std::cos(radians);
        const f32 s = std::sin(radians);
        return {
            {c, 0.0f, -s, 0.0f},
            {0.0f, 1.0f, 0.0f, 0.0f},
            {s, 0.0f, c, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static Mat4 rotation_z(f32 radians) noexcept {
        const f32 c = std::cos(radians);
        const f32 s = std::sin(radians);
        return {
            {c, s, 0.0f, 0.0f},
            {-s, c, 0.0f, 0.0f},
            {0.0f, 0.0f, 1.0f, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static Mat4 rotation_axis_angle(Vec3 axis, f32 radians) noexcept {
        const Vec3 a = normalize(axis);
        const f32 c = std::cos(radians);
        const f32 s = std::sin(radians);
        const f32 t = 1.0f - c;

        return {
            {t * a.x * a.x + c,       t * a.x * a.y + s * a.z, t * a.x * a.z - s * a.y, 0.0f},
            {t * a.x * a.y - s * a.z, t * a.y * a.y + c,       t * a.y * a.z + s * a.x, 0.0f},
            {t * a.x * a.z + s * a.y, t * a.y * a.z - s * a.x, t * a.z * a.z + c,       0.0f},
            {0.0f,                    0.0f,                    0.0f,                    1.0f},
        };
    }

    // 右手坐标系观察矩阵（look-at）
    static Mat4 look_at_rh(Vec3 eye, Vec3 target, Vec3 up = Vec3::up()) noexcept {
        const Vec3 f = normalize(target - eye);
        const Vec3 s = normalize(cross(f, up));
        const Vec3 u = cross(s, f);
        return {
            {s.x, u.x, -f.x, 0.0f},
            {s.y, u.y, -f.y, 0.0f},
            {s.z, u.z, -f.z, 0.0f},
            {-dot(s, eye), -dot(u, eye), dot(f, eye), 1.0f},
        };
    }

    // 右手坐标系 Vulkan 透视投影矩阵，裁剪空间 Z 范围为 [0, 1]
    static Mat4 perspective_rh_zo(f32 fov_y_rad, f32 aspect, f32 z_near, f32 z_far) noexcept {
        const f32 f = 1.0f / std::tan(fov_y_rad * 0.5f);
        return {
            {f / aspect, 0.0f, 0.0f, 0.0f},
            {0.0f, f, 0.0f, 0.0f},
            {0.0f, 0.0f, z_far / (z_near - z_far), -1.0f},
            {0.0f, 0.0f, (z_far * z_near) / (z_near - z_far), 0.0f},
        };
    }

    // 右手坐标系 Vulkan 反向 Z（Reversed-Z）透视投影：近平面 -> 1，远平面 -> 0
    static Mat4 perspective_rh_zo_reversed(f32 fov_y_rad, f32 aspect, f32 z_near, f32 z_far) noexcept {
        const f32 f = 1.0f / std::tan(fov_y_rad * 0.5f);
        return {
            {f / aspect, 0.0f, 0.0f, 0.0f},
            {0.0f, f, 0.0f, 0.0f},
            {0.0f, 0.0f, z_near / (z_far - z_near), -1.0f},
            {0.0f, 0.0f, (z_far * z_near) / (z_far - z_near), 0.0f},
        };
    }

    // 右手坐标系 Vulkan 正交投影矩阵，裁剪空间 Z 范围为 [0, 1]
    static constexpr Mat4 ortho_rh_zo(f32 left, f32 right, f32 bottom, f32 top, f32 z_near, f32 z_far) noexcept {
        return {
            {2.0f / (right - left), 0.0f, 0.0f, 0.0f},
            {0.0f, 2.0f / (top - bottom), 0.0f, 0.0f},
            {0.0f, 0.0f, -1.0f / (z_far - z_near), 0.0f},
            {-(right + left) / (right - left), -(top + bottom) / (top - bottom), -z_near / (z_far - z_near), 1.0f},
        };
    }

    constexpr Vec4& operator[](usize col) noexcept { return cols[col]; }
    constexpr const Vec4& operator[](usize col) const noexcept { return cols[col]; }
    f32* data() noexcept { return &cols[0].x; }
    const f32* data() const noexcept { return &cols[0].x; }

    constexpr Vec4 operator*(Vec4 v) const noexcept {
        return cols[0] * v.x + cols[1] * v.y + cols[2] * v.z + cols[3] * v.w;
    }

    constexpr Mat4 operator*(const Mat4& rhs) const noexcept {
        return {
            (*this) * rhs.cols[0],
            (*this) * rhs.cols[1],
            (*this) * rhs.cols[2],
            (*this) * rhs.cols[3],
        };
    }

    constexpr Vec3 transform_point(Vec3 p) const noexcept {
        const Vec4 r = (*this) * Vec4{p, 1.0f};
        return approx_eq(r.w, 1.0f) ? r.xyz() : (r.xyz() / r.w);
    }

    constexpr Vec3 transform_vector(Vec3 v) const noexcept {
        return ((*this) * Vec4{v, 0.0f}).xyz();
    }

    constexpr Mat3 upper_left_mat3() const noexcept {
        return {cols[0].xyz(), cols[1].xyz(), cols[2].xyz()};
    }

    constexpr Mat4 transpose() const noexcept {
        return {
            {cols[0].x, cols[1].x, cols[2].x, cols[3].x},
            {cols[0].y, cols[1].y, cols[2].y, cols[3].y},
            {cols[0].z, cols[1].z, cols[2].z, cols[3].z},
            {cols[0].w, cols[1].w, cols[2].w, cols[3].w},
        };
    }

    constexpr f32 determinant() const noexcept {
        const f64 s0 = static_cast<f64>(cols[0].x) * cols[1].y - static_cast<f64>(cols[1].x) * cols[0].y;
        const f64 s1 = static_cast<f64>(cols[0].x) * cols[2].y - static_cast<f64>(cols[2].x) * cols[0].y;
        const f64 s2 = static_cast<f64>(cols[0].x) * cols[3].y - static_cast<f64>(cols[3].x) * cols[0].y;
        const f64 s3 = static_cast<f64>(cols[1].x) * cols[2].y - static_cast<f64>(cols[2].x) * cols[1].y;
        const f64 s4 = static_cast<f64>(cols[1].x) * cols[3].y - static_cast<f64>(cols[3].x) * cols[1].y;
        const f64 s5 = static_cast<f64>(cols[2].x) * cols[3].y - static_cast<f64>(cols[3].x) * cols[2].y;

        const f64 c5 = static_cast<f64>(cols[2].z) * cols[3].w - static_cast<f64>(cols[3].z) * cols[2].w;
        const f64 c4 = static_cast<f64>(cols[1].z) * cols[3].w - static_cast<f64>(cols[3].z) * cols[1].w;
        const f64 c3 = static_cast<f64>(cols[1].z) * cols[2].w - static_cast<f64>(cols[2].z) * cols[1].w;
        const f64 c2 = static_cast<f64>(cols[0].z) * cols[3].w - static_cast<f64>(cols[3].z) * cols[0].w;
        const f64 c1 = static_cast<f64>(cols[0].z) * cols[2].w - static_cast<f64>(cols[2].z) * cols[0].w;
        const f64 c0 = static_cast<f64>(cols[0].z) * cols[1].w - static_cast<f64>(cols[1].z) * cols[0].w;

        return static_cast<f32>(s0 * c5 - s1 * c4 + s2 * c3 + s3 * c2 - s4 * c1 + s5 * c0);
    }

    Result<Mat4> inverse() const {
        const auto m = [&](int col, int row) -> f64 {
            return static_cast<f64>(cols[col][static_cast<usize>(row)]);
        };

        const f64 s0 = m(0, 0) * m(1, 1) - m(1, 0) * m(0, 1);
        const f64 s1 = m(0, 0) * m(2, 1) - m(2, 0) * m(0, 1);
        const f64 s2 = m(0, 0) * m(3, 1) - m(3, 0) * m(0, 1);
        const f64 s3 = m(1, 0) * m(2, 1) - m(2, 0) * m(1, 1);
        const f64 s4 = m(1, 0) * m(3, 1) - m(3, 0) * m(1, 1);
        const f64 s5 = m(2, 0) * m(3, 1) - m(3, 0) * m(2, 1);

        const f64 c5 = m(2, 2) * m(3, 3) - m(3, 2) * m(2, 3);
        const f64 c4 = m(1, 2) * m(3, 3) - m(3, 2) * m(1, 3);
        const f64 c3 = m(1, 2) * m(2, 3) - m(2, 2) * m(1, 3);
        const f64 c2 = m(0, 2) * m(3, 3) - m(3, 2) * m(0, 3);
        const f64 c1 = m(0, 2) * m(2, 3) - m(2, 2) * m(0, 3);
        const f64 c0 = m(0, 2) * m(1, 3) - m(1, 2) * m(0, 3);

        const f64 det = s0 * c5 - s1 * c4 + s2 * c3 + s3 * c2 - s4 * c1 + s5 * c0;
        if (std::abs(det) <= kEpsilon64) {
            return err(ErrorCode::InvalidArgument, "Mat4 is singular and cannot be inverted");
        }
        const f64 inv_det = 1.0 / det;

        const auto f = [&](f64 v) -> f32 { return static_cast<f32>(v * inv_det); };

        return Mat4{
            {
                f( m(1, 1) * c5 - m(2, 1) * c4 + m(3, 1) * c3),
                f(-m(0, 1) * c5 + m(2, 1) * c2 - m(3, 1) * c1),
                f( m(0, 1) * c4 - m(1, 1) * c2 + m(3, 1) * c0),
                f(-m(0, 1) * c3 + m(1, 1) * c1 - m(2, 1) * c0),
            },
            {
                f(-m(1, 0) * c5 + m(2, 0) * c4 - m(3, 0) * c3),
                f( m(0, 0) * c5 - m(2, 0) * c2 + m(3, 0) * c1),
                f(-m(0, 0) * c4 + m(1, 0) * c2 - m(3, 0) * c0),
                f( m(0, 0) * c3 - m(1, 0) * c1 + m(2, 0) * c0),
            },
            {
                f( m(1, 3) * s5 - m(2, 3) * s4 + m(3, 3) * s3),
                f(-m(0, 3) * s5 + m(2, 3) * s2 - m(3, 3) * s1),
                f( m(0, 3) * s4 - m(1, 3) * s2 + m(3, 3) * s0),
                f(-m(0, 3) * s3 + m(1, 3) * s1 - m(2, 3) * s0),
            },
            {
                f(-m(1, 2) * s5 + m(2, 2) * s4 - m(3, 2) * s3),
                f( m(0, 2) * s5 - m(2, 2) * s2 + m(3, 2) * s1),
                f(-m(0, 2) * s4 + m(1, 2) * s2 - m(3, 2) * s0),
                f( m(0, 2) * s3 - m(1, 2) * s1 + m(2, 2) * s0),
            },
        };
    }

    constexpr bool operator==(const Mat4&) const noexcept = default;
};

static_assert(std::is_trivially_copyable_v<Mat3> && sizeof(Mat3) == 36);
static_assert(std::is_trivially_copyable_v<Mat4> && sizeof(Mat4) == 64);

constexpr bool approx_eq(const Mat3& a, const Mat3& b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a[0], b[0], eps) && approx_eq(a[1], b[1], eps) && approx_eq(a[2], b[2], eps);
}

constexpr bool approx_eq(const Mat4& a, const Mat4& b, f32 eps = kEpsilon) noexcept {
    return approx_eq(a[0], b[0], eps) && approx_eq(a[1], b[1], eps) &&
           approx_eq(a[2], b[2], eps) && approx_eq(a[3], b[3], eps);
}

} // namespace vx::math
