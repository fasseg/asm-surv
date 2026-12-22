//! Small vector, matrix and quaternion helpers.

pub type Vec3 = [f32; 3];

pub fn add(a: Vec3, b: Vec3) -> Vec3 {
    [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
}

pub fn sub(a: Vec3, b: Vec3) -> Vec3 {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}

pub fn scale(a: Vec3, s: f32) -> Vec3 {
    a.map(|v| v * s)
}

pub fn dot(a: Vec3, b: Vec3) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}

pub fn cross(a: Vec3, b: Vec3) -> Vec3 {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}

/// None when the vector has no usable direction.
pub fn normalize(a: Vec3) -> Option<Vec3> {
    // f64 keeps tiny triangles from underflowing.
    let v = a.map(f64::from);
    let len = dot64(v, v).sqrt();
    // Adding zero turns -0 into 0, so equal directions weld bytewise.
    (len > 1e-30 && len.is_finite()).then(|| v.map(|c| (c / len) as f32 + 0.0))
}

/// Any unit vector perpendicular to a unit vector.
pub fn perpendicular(n: Vec3) -> Vec3 {
    let axis = if n[0].abs() < 0.9 { [1.0, 0.0, 0.0] } else { [0.0, 1.0, 0.0] };
    normalize(cross(axis, n)).unwrap_or([1.0, 0.0, 0.0])
}

type DVec3 = [f64; 3];

fn dot64(a: DVec3, b: DVec3) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}

fn cross64(a: DVec3, b: DVec3) -> DVec3 {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}

/// Affine transform: three basis columns and a translation.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Affine {
    pub columns: [DVec3; 3],
    pub translation: DVec3,
}

/// Translation, unit quaternion (xyzw) and uniform positive scale.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Placement {
    pub translation: Vec3,
    pub rotation: [f32; 4],
    pub scale: f32,
}

impl Affine {
    pub const IDENTITY: Self = Self {
        columns: [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]],
        translation: [0.0; 3],
    };

    /// From a column-major 4x4 matrix as glTF stores it.
    pub fn from_gltf(m: [[f32; 4]; 4]) -> Self {
        let col = |i: usize| [m[i][0], m[i][1], m[i][2]].map(f64::from);
        Self { columns: [col(0), col(1), col(2)], translation: col(3) }
    }

    fn vector(&self, v: DVec3) -> DVec3 {
        let [a, b, c] = self.columns;
        std::array::from_fn(|i| a[i] * v[0] + b[i] * v[1] + c[i] * v[2])
    }

    /// `self * child`.
    pub fn mul(&self, child: &Self) -> Self {
        let t = self.vector(child.translation);
        Self {
            columns: child.columns.map(|c| self.vector(c)),
            translation: std::array::from_fn(|i| t[i] + self.translation[i]),
        }
    }

    pub fn transform_point(&self, p: Vec3) -> Vec3 {
        let v = self.vector(p.map(f64::from));
        std::array::from_fn(|i| (v[i] + self.translation[i]) as f32)
    }

    pub fn transform_vector(&self, v: Vec3) -> Vec3 {
        self.vector(v.map(f64::from)).map(|c| c as f32)
    }

    pub fn determinant(&self) -> f64 {
        dot64(cross64(self.columns[0], self.columns[1]), self.columns[2])
    }

    /// Matrix for normals: the inverse transpose up to a positive factor. Built from
    /// cofactors, so it also works for flattening (singular) transforms.
    pub fn normal_matrix(&self) -> Self {
        let [a, b, c] = self.columns;
        let sign = if self.determinant() < 0.0 { -1.0 } else { 1.0 };
        Self {
            columns: [cross64(b, c), cross64(c, a), cross64(a, b)].map(|v| v.map(|x| x * sign)),
            translation: [0.0; 3],
        }
    }

    /// Some when the matrix is translation * rotation * positive uniform scale.
    pub fn decompose(&self) -> Option<Placement> {
        const TOLERANCE: f64 = 1e-4;
        let lengths = self.columns.map(|c| dot64(c, c).sqrt());
        let scale = (lengths[0] + lengths[1] + lengths[2]) / 3.0;
        // Written so that NaN fails too.
        let positive = scale > 1e-12 && scale.is_finite() && self.determinant() > 0.0;
        if !positive || lengths.iter().any(|l| (l / scale - 1.0).abs() > TOLERANCE) {
            return None;
        }
        let [x, y, z] = self.columns.map(|c| c.map(|v| v / scale));
        if [dot64(x, y), dot64(y, z), dot64(z, x)].iter().any(|d| d.abs() > TOLERANCE) {
            return None;
        }
        Some(Placement {
            translation: self.translation.map(|v| v as f32),
            rotation: quaternion([x, y, z]),
            scale: scale as f32,
        })
    }
}

/// Unit quaternion (xyzw, w >= 0) from rotation matrix columns.
fn quaternion([x, y, z]: [DVec3; 3]) -> [f32; 4] {
    let trace = x[0] + y[1] + z[2];
    let q = if trace > 0.0 {
        [y[2] - z[1], z[0] - x[2], x[1] - y[0], 1.0 + trace]
    } else if x[0] > y[1] && x[0] > z[2] {
        [1.0 + x[0] - y[1] - z[2], x[1] + y[0], z[0] + x[2], y[2] - z[1]]
    } else if y[1] > z[2] {
        [x[1] + y[0], 1.0 + y[1] - x[0] - z[2], y[2] + z[1], z[0] - x[2]]
    } else {
        [z[0] + x[2], y[2] + z[1], 1.0 + z[2] - x[0] - y[1], x[1] - y[0]]
    };
    let len = q.iter().map(|v| v * v).sum::<f64>().sqrt();
    let len = if q[3] < 0.0 { -len } else { len };
    q.map(|v| (v / len) as f32)
}

impl Placement {
    pub const IDENTITY: Self =
        Self { translation: [0.0; 3], rotation: [0.0, 0.0, 0.0, 1.0], scale: 1.0 };

    pub fn transform_point(&self, p: Vec3) -> Vec3 {
        let [x, y, z, w] = self.rotation;
        let axis = [x, y, z];
        // v + 2w(q x v) + 2 q x (q x v)
        let t = scale(cross(axis, p), 2.0);
        let rotated = add(p, add(scale(t, w), cross(axis, t)));
        add(scale(rotated, self.scale), self.translation)
    }
}

/// Axis-aligned box that grows to include points.
#[derive(Clone, Copy, Debug)]
pub struct Bounds {
    pub min: Vec3,
    pub max: Vec3,
}

impl Bounds {
    pub const EMPTY: Self = Self { min: [f32::INFINITY; 3], max: [f32::NEG_INFINITY; 3] };

    pub fn include(&mut self, p: Vec3) {
        for (i, v) in p.into_iter().enumerate() {
            self.min[i] = self.min[i].min(v);
            self.max[i] = self.max[i].max(v);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Rotation by `angle` around y, with per-axis scale.
    fn rotated(angle: f64, s: DVec3) -> Affine {
        let (sin, cos) = angle.sin_cos();
        Affine {
            columns: [
                [cos * s[0], 0.0, -sin * s[0]],
                [0.0, s[1], 0.0],
                [sin * s[2], 0.0, cos * s[2]],
            ],
            translation: [1.0, 2.0, 3.0],
        }
    }

    fn assert_close(a: Vec3, b: Vec3) {
        assert!(sub(a, b).iter().all(|d| d.abs() < 1e-5), "{a:?} != {b:?}");
    }

    #[test]
    fn uniform_scale_round_trips() {
        // Angles past 120 degrees exercise the negative-trace quaternion branches.
        for step in 0..24 {
            let y = rotated(f64::from(step) * 0.3, [2.5; 3]);
            let x_turn = Affine {
                columns: [[1.0, 0.0, 0.0], [0.0, -1.0, 0.0], [0.0, 0.0, -1.0]],
                translation: [0.0; 3],
            };
            for m in [y, y.mul(&x_turn)] {
                let placement = m.decompose().expect("uniform");
                assert!((placement.scale - 2.5).abs() < 1e-5);
                let p = [0.3, -0.7, 1.1];
                assert_close(placement.transform_point(p), m.transform_point(p));
            }
        }
    }

    #[test]
    fn mirrored_non_uniform_sheared_and_singular_are_rejected() {
        assert!(rotated(0.4, [-1.0, 1.0, 1.0]).decompose().is_none());
        assert!(rotated(0.4, [-1.0, -1.0, -1.0]).decompose().is_none());
        assert!(rotated(0.4, [1.0, 1.01, 1.0]).decompose().is_none());
        assert!(rotated(0.4, [0.0; 3]).decompose().is_none());
        let mut sheared = Affine::IDENTITY;
        sheared.columns[1] = [0.1, 0.995, 0.0];
        assert!(sheared.decompose().is_none());
        // Two mirrored axes are a rotation.
        assert!(rotated(0.4, [-1.0, 1.0, -1.0]).decompose().is_some());
    }

    #[test]
    fn normals_stay_perpendicular() {
        for s in [[1.0, 4.0, 0.5], [-1.0, 4.0, 0.5]] {
            let m = rotated(0.7, s);
            let n = normalize([1.0, 1.0, 0.0]).unwrap();
            let surface = [1.0, -1.0, 0.0];
            let moved = m.normal_matrix().transform_vector(n);
            assert!(dot(moved, m.transform_vector(surface)).abs() < 1e-5);
            assert!(dot(moved, m.transform_vector(n)) > 0.0, "still points outwards");
        }
    }
}
