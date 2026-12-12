/*
 * xMDS - vfit.c : rational approximation of Touchstone data by vector
 * fitting, used for the time-domain model of the S1P / S2P blocks.
 *
 *   S(s) ~ D + sum_n c_n phi_n(s)          (common poles for all S_jk)
 *
 * with the real basis of Gustavsen's vectfit3:
 *   real pole p          phi = 1/(s-p)
 *   pair p, p* (Im p>0)  phi1 = 1/(s-p) + 1/(s-p*), phi2 = j/(s-p) - j/(s-p*)
 * so that c1 phi1 + c2 phi2 = r/(s-p) + conj(r)/(s-conj(p)), r = c1 + j c2.
 *
 * Steps (B. Gustavsen, A. Semlyen, IEEE Trans. Power Delivery 14(3),
 * 1999; relaxed form, IEEE TPWRD 21(3), 2006; fast QR form, Deschrijver
 * et al., IEEE MWCL 18(6), 2008):
 *   1. starting poles: complex pairs spread over the band, Re = -Im/100
 *   2. pole relocation, repeated: solve the linearised problem
 *        sum c phi + d - H (sum ct phi + dt) = 0
 *      for every element with one common sigma function (ct, dt); the
 *      new poles are the zeros of sigma, the eigenvalues of
 *      A - b ct^T / dt; unstable poles are reflected
 *   3. residues and D by linear least squares with the final poles
 *   4. if the data are passive, the model is made passive (largest
 *      singular value of S(jw) below 1 at every frequency) by small
 *      corrections of the residues, the in-band change being minimised;
 *      as a last resort the model is scaled
 * The frequency is normalised to the highest data frequency; a DC sample
 * (real part at the lowest frequency) is added when the data have none,
 * so that the bias point of the model is defined.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "xmds.h"         /* before complex.h: Dataset has a member "complex" */
#include <complex.h>

#define MAXM (VF_MAXP * VF_MAXP)
#define VF_MAXV 3000            /* passivity constraints per step       */
#define VF_RELOC 400            /* samples used to relocate the poles   */

typedef struct {
    int     ns;                 /* samples                               */
    double  *w;                 /* normalised angular frequency          */
    double complex *h[MAXM];    /* data per element                      */
    int     m, np;              /* elements, ports                       */
} Fdata;

/* ------------------------------------------------------------------ */
/* linear algebra                                                     */
/* ------------------------------------------------------------------ */

/* Householder triangularisation of the first nqr columns of the m x ncol
   row-major matrix A; the transformations are applied to all columns,
   so right-hand sides placed after the nqr columns get Q^T b */
static void qr_inplace(double *A, int m, int ncol, int nqr, double *v)
{
    int i, j, k;
    for (k = 0; k < nqr && k < m; k++) {
        double norm = 0, alpha, vn = 0;
        for (i = k; i < m; i++) norm += A[i * ncol + k] * A[i * ncol + k];
        norm = sqrt(norm);
        if (norm == 0) continue;
        alpha = A[k * ncol + k] > 0 ? -norm : norm;
        for (i = k; i < m; i++) v[i] = A[i * ncol + k];
        v[k] -= alpha;
        for (i = k; i < m; i++) vn += v[i] * v[i];
        if (vn == 0) continue;
        for (j = k; j < ncol; j++) {
            double dot = 0, f;
            for (i = k; i < m; i++) dot += v[i] * A[i * ncol + j];
            f = 2 * dot / vn;
            if (f == 0) continue;
            for (i = k; i < m; i++) A[i * ncol + j] -= f * v[i];
        }
    }
}

/* least squares min |A x - b| for nrhs right-hand sides; A is m x n
   (row-major), B is m x nrhs, X gets n x nrhs. The columns of A are
   scaled to unit norm first. Returns 0 if A is rank deficient. */
static int lsq(const double *A, int m, int n, const double *B, int nrhs,
               double *X)
{
    int nc = n + nrhs, i, j, k, ok = 1;
    double *M = malloc(sizeof(double) * (size_t)m * nc);
    double *sc = malloc(sizeof(double) * n);
    double *v = malloc(sizeof(double) * m);
    for (j = 0; j < n; j++) {
        double s = 0;
        for (i = 0; i < m; i++) s += A[i * n + j] * A[i * n + j];
        sc[j] = s > 0 ? 1.0 / sqrt(s) : 1.0;
    }
    for (i = 0; i < m; i++) {
        for (j = 0; j < n; j++) M[i * nc + j] = A[i * n + j] * sc[j];
        for (k = 0; k < nrhs; k++) M[i * nc + n + k] = B[i * nrhs + k];
    }
    qr_inplace(M, m, nc, n, v);
    for (k = 0; k < nrhs; k++)
        for (j = n - 1; j >= 0; j--) {
            double s = M[j * nc + n + k];
            for (i = j + 1; i < n; i++) s -= M[j * nc + i] * X[i * nrhs + k];
            if (fabs(M[j * nc + j]) < 1e-14) { ok = 0; X[j * nrhs + k] = 0; }
            else X[j * nrhs + k] = s / M[j * nc + j];
        }
    for (j = 0; j < n; j++)
        for (k = 0; k < nrhs; k++) X[j * nrhs + k] *= sc[j];
    free(M); free(sc); free(v);
    return ok;
}

/* eigenvalues of a real general matrix: balancing, reduction to
   Hessenberg form and shifted QR (after Numerical Recipes, 2nd ed.).
   a is (n+1) x (n+1), 1-based. Returns 0 on failure. */
#define AA(i, j) a[(i) * (n + 1) + (j)]
static void balance(double *a, int n)
{
    const double RADIX = 2.0, sqrdx = 4.0;
    int last = 0, i, j;
    while (!last) {
        last = 1;
        for (i = 1; i <= n; i++) {
            double r = 0, c = 0, f, g, s;
            for (j = 1; j <= n; j++)
                if (j != i) { c += fabs(AA(j, i)); r += fabs(AA(i, j)); }
            if (c == 0 || r == 0) continue;
            g = r / RADIX; f = 1.0; s = c + r;
            while (c < g) { f *= RADIX; c *= sqrdx; }
            g = r * RADIX;
            while (c > g) { f /= RADIX; c /= sqrdx; }
            if ((c + r) / f < 0.95 * s) {
                last = 0;
                g = 1.0 / f;
                for (j = 1; j <= n; j++) AA(i, j) *= g;
                for (j = 1; j <= n; j++) AA(j, i) *= f;
            }
        }
    }
}

static void hessenberg(double *a, int n)
{
    int m, i, j;
    for (m = 2; m < n; m++) {
        double x = 0, y, t;
        i = m;
        for (j = m; j <= n; j++)
            if (fabs(AA(j, m - 1)) > fabs(x)) { x = AA(j, m - 1); i = j; }
        if (i != m) {
            for (j = m - 1; j <= n; j++) { t = AA(i, j); AA(i, j) = AA(m, j); AA(m, j) = t; }
            for (j = 1; j <= n; j++) { t = AA(j, i); AA(j, i) = AA(j, m); AA(j, m) = t; }
        }
        if (x != 0)
            for (i = m + 1; i <= n; i++)
                if ((y = AA(i, m - 1)) != 0) {
                    y /= x;
                    AA(i, m - 1) = y;
                    for (j = m; j <= n; j++) AA(i, j) -= y * AA(m, j);
                    for (j = 1; j <= n; j++) AA(j, m) += y * AA(j, i);
                }
    }
}

#define SIGN(a, b) ((b) >= 0.0 ? fabs(a) : -fabs(a))
static int hqr(double *a, int n, double *wr, double *wi)
{
    int nn, m, l, k, j, its, i, mmin;
    double z = 0, y, x, w, v, u, t, s, r = 0, q = 0, p = 0, anorm = 0;

    for (i = 1; i <= n; i++)
        for (j = (i - 1 > 1 ? i - 1 : 1); j <= n; j++) anorm += fabs(AA(i, j));
    nn = n;
    t = 0.0;
    while (nn >= 1) {
        its = 0;
        do {
            for (l = nn; l >= 2; l--) {
                s = fabs(AA(l - 1, l - 1)) + fabs(AA(l, l));
                if (s == 0.0) s = anorm;
                if (fabs(AA(l, l - 1)) + s == s) { AA(l, l - 1) = 0.0; break; }
            }
            x = AA(nn, nn);
            if (l == nn) {
                wr[nn] = x + t;
                wi[nn--] = 0.0;
            } else {
                y = AA(nn - 1, nn - 1);
                w = AA(nn, nn - 1) * AA(nn - 1, nn);
                if (l == nn - 1) {
                    p = 0.5 * (y - x);
                    q = p * p + w;
                    z = sqrt(fabs(q));
                    x += t;
                    if (q >= 0.0) {
                        z = p + SIGN(z, p);
                        wr[nn - 1] = wr[nn] = x + z;
                        if (z != 0) wr[nn] = x - w / z;
                        wi[nn - 1] = wi[nn] = 0.0;
                    } else {
                        wr[nn - 1] = wr[nn] = x + p;
                        wi[nn - 1] = -(wi[nn] = z);
                    }
                    nn -= 2;
                } else {
                    if (its == 60) return 0;
                    if (its == 10 || its == 20 || its == 40) {
                        t += x;
                        for (i = 1; i <= nn; i++) AA(i, i) -= x;
                        s = fabs(AA(nn, nn - 1)) + fabs(AA(nn - 1, nn - 2));
                        y = x = 0.75 * s;
                        w = -0.4375 * s * s;
                    }
                    ++its;
                    for (m = nn - 2; m >= l; m--) {
                        z = AA(m, m);
                        r = x - z;
                        s = y - z;
                        p = (r * s - w) / AA(m + 1, m) + AA(m, m + 1);
                        q = AA(m + 1, m + 1) - z - r - s;
                        r = AA(m + 2, m + 1);
                        s = fabs(p) + fabs(q) + fabs(r);
                        p /= s; q /= s; r /= s;
                        if (m == l) break;
                        u = fabs(AA(m, m - 1)) * (fabs(q) + fabs(r));
                        v = fabs(p) * (fabs(AA(m - 1, m - 1)) + fabs(z) +
                                       fabs(AA(m + 1, m + 1)));
                        if (u + v == v) break;
                    }
                    for (i = m + 2; i <= nn; i++) {
                        AA(i, i - 2) = 0.0;
                        if (i != m + 2) AA(i, i - 3) = 0.0;
                    }
                    for (k = m; k <= nn - 1; k++) {
                        if (k != m) {
                            p = AA(k, k - 1);
                            q = AA(k + 1, k - 1);
                            r = 0.0;
                            if (k != nn - 1) r = AA(k + 2, k - 1);
                            if ((x = fabs(p) + fabs(q) + fabs(r)) != 0.0) {
                                p /= x; q /= x; r /= x;
                            }
                        }
                        if ((s = SIGN(sqrt(p * p + q * q + r * r), p)) != 0.0) {
                            if (k == m) {
                                if (l != m) AA(k, k - 1) = -AA(k, k - 1);
                            } else
                                AA(k, k - 1) = -s * x;
                            p += s;
                            x = p / s; y = q / s; z = r / s;
                            q /= p; r /= p;
                            for (j = k; j <= nn; j++) {
                                p = AA(k, j) + q * AA(k + 1, j);
                                if (k != nn - 1) {
                                    p += r * AA(k + 2, j);
                                    AA(k + 2, j) -= p * z;
                                }
                                AA(k + 1, j) -= p * y;
                                AA(k, j) -= p * x;
                            }
                            mmin = nn < k + 3 ? nn : k + 3;
                            for (i = l; i <= mmin; i++) {
                                p = x * AA(i, k) + y * AA(i, k + 1);
                                if (k != nn - 1) {
                                    p += z * AA(i, k + 2);
                                    AA(i, k + 2) -= p * r;
                                }
                                AA(i, k + 1) -= p * q;
                                AA(i, k) -= p;
                            }
                        }
                    }
                }
            }
        } while (l < nn - 1);
    }
    return 1;
}
#undef AA

/* ------------------------------------------------------------------ */
/* poles and basis                                                    */
/* ------------------------------------------------------------------ */
typedef struct {
    int n;
    int kind[VF_MAXN];          /* 0 real, 1 first of pair, 2 second   */
    double complex p[VF_MAXN];  /* pair: p[i] has Im > 0, p[i+1] = conj */
} Poles;

static void basis(const Poles *P, double complex s, double complex *phi)
{
    int i;
    for (i = 0; i < P->n; i++) {
        if (P->kind[i] == 0) phi[i] = 1.0 / (s - P->p[i]);
        else {
            double complex a = 1.0 / (s - P->p[i]), b = 1.0 / (s - conj(P->p[i]));
            phi[i] = a + b;
            phi[i + 1] = I * a - I * b;
            i++;
        }
    }
}

static void start_poles(Poles *P, int n, double wmin)
{
    int npair = n / 2, k, i = 0;
    for (k = 0; k < npair; k++) {
        double b;
        if (npair == 1) b = sqrt(wmin);
        else if (wmin < 0.01)
            b = wmin * pow(1.0 / wmin, (double)k / (npair - 1));
        else
            b = wmin + (1.0 - wmin) * k / (npair - 1);
        P->kind[i] = 1; P->p[i] = -b / 100.0 + I * b; i++;
        P->kind[i] = 2; P->p[i] = conj(P->p[i - 1]); i++;
    }
    if (n & 1) { P->kind[i] = 0; P->p[i] = -1.0; i++; }
    P->n = i;
}

/* poles from eigenvalues: reflected into the left half plane, sorted
   real ones first, then pairs by increasing |Im| */
static void set_poles(Poles *P, const double *wr, const double *wi, int n)
{
    double re[VF_MAXN], im[VF_MAXN];
    int i, j, k = 0;
    for (i = 1; i <= n; i++) {
        double r = wr[i], m = wi[i], mag = hypot(r, m);
        if (fabs(m) < 1e-10 * (mag > 0 ? mag : 1)) m = 0;
        if (r > 0) r = -r;
        if (r == 0) r = -1e-6 * (mag > 0 ? mag : 1);
        if (m < 0) continue;                 /* the conjugate is added  */
        re[k] = r; im[k] = m; k++;
    }
    /* sort: real first, then by imaginary part */
    for (i = 1; i < k; i++)
        for (j = i; j > 0; j--) {
            int swap = (im[j - 1] != 0 && im[j] == 0) ||
                       (im[j - 1] != 0 && im[j] != 0 && im[j] < im[j - 1]) ||
                       (im[j - 1] == 0 && im[j] == 0 && re[j] > re[j - 1]);
            double t;
            if (!swap) break;
            t = re[j]; re[j] = re[j - 1]; re[j - 1] = t;
            t = im[j]; im[j] = im[j - 1]; im[j - 1] = t;
        }
    P->n = 0;
    for (i = 0; i < k && P->n < VF_MAXN; i++) {
        if (im[i] == 0) { P->kind[P->n] = 0; P->p[P->n++] = re[i]; }
        else if (P->n + 1 < VF_MAXN) {
            P->kind[P->n] = 1; P->p[P->n++] = re[i] + I * im[i];
            P->kind[P->n] = 2; P->p[P->n++] = re[i] - I * im[i];
        }
    }
}

/* one pole relocation; returns 0 if the poles are kept */
static int relocate(const Fdata *F, Poles *P, double complex *phi_all)
{
    int N = P->n, N1 = N + 1, ns = F->ns, rows = 2 * ns, i, j, k, m;
    int brow = F->m * N1 + 1, ok;
    double *A = malloc(sizeof(double) * (size_t)rows * 2 * N1);
    double *v = malloc(sizeof(double) * rows);
    double *Bm = calloc((size_t)brow * N1, sizeof(double));
    double *rhs = calloc(brow, sizeof(double));
    double *x = malloc(sizeof(double) * N1);
    double *Z, *wr, *wi, scale = 0, dt;

    for (m = 0; m < F->m; m++)
        for (i = 0; i < ns; i++) scale += creal(F->h[m][i] * conj(F->h[m][i]));
    scale = sqrt(scale) / ns;
    if (scale == 0) scale = 1;

    for (m = 0; m < F->m; m++) {
        for (i = 0; i < ns; i++) {
            double complex *ph = phi_all + (size_t)i * N, hv = F->h[m][i];
            double *r1 = A + (size_t)(2 * i) * 2 * N1, *r2 = r1 + 2 * N1;
            for (k = 0; k < N; k++) {
                double complex t = -hv * ph[k];
                r1[k] = creal(ph[k]); r2[k] = cimag(ph[k]);
                r1[N1 + k] = creal(t); r2[N1 + k] = cimag(t);
            }
            r1[N] = 1; r2[N] = 0;
            r1[N1 + N] = -creal(hv); r2[N1 + N] = -cimag(hv);
        }
        qr_inplace(A, rows, 2 * N1, 2 * N1, v);
        for (j = 0; j < N1; j++)
            for (k = j; k < N1; k++)
                Bm[(size_t)(m * N1 + j) * N1 + k] =
                    A[(size_t)(N1 + j) * 2 * N1 + N1 + k];
    }
    /* relaxation: Re sum sigma(s_i) = ns */
    for (k = 0; k < N; k++) {
        double s = 0;
        for (i = 0; i < ns; i++) s += creal(phi_all[(size_t)i * N + k]);
        Bm[(size_t)(brow - 1) * N1 + k] = scale * s;
    }
    Bm[(size_t)(brow - 1) * N1 + N] = scale * ns;
    rhs[brow - 1] = scale * ns;
    lsq(Bm, brow, N1, rhs, 1, x);
    dt = x[N];
    if (fabs(dt) < 1e-8) dt = dt < 0 ? -1e-8 : 1e-8;

    /* zeros of sigma: eig(A - b ct^T / dt) */
    Z = calloc((size_t)(N + 1) * (N + 1), sizeof(double));
    wr = malloc(sizeof(double) * (N + 1));
    wi = malloc(sizeof(double) * (N + 1));
#define ZZ(i, j) Z[(size_t)(i) * (N + 1) + (j)]
    for (i = 0; i < N; i++) {
        double bi;
        if (P->kind[i] == 0) { ZZ(i + 1, i + 1) = creal(P->p[i]); bi = 1; }
        else if (P->kind[i] == 1) {
            ZZ(i + 1, i + 1) = creal(P->p[i]);
            ZZ(i + 1, i + 2) = cimag(P->p[i]);
            bi = 2;
        } else {
            ZZ(i + 1, i + 1) = creal(P->p[i]);
            ZZ(i + 1, i) = -cimag(P->p[i - 1]);
            bi = 0;
        }
        for (j = 0; j < N; j++) ZZ(i + 1, j + 1) -= bi * x[j] / dt;
    }
#undef ZZ
    balance(Z, N);
    hessenberg(Z, N);
    ok = hqr(Z, N, wr, wi);
    if (ok) set_poles(P, wr, wi, N);
    free(A); free(v); free(Bm); free(rhs); free(x); free(Z); free(wr); free(wi);
    return ok;
}

static double complex *phi_matrix(const Fdata *F, const Poles *P)
{
    double complex *ph = malloc(sizeof(double complex) * (size_t)F->ns * P->n);
    int i;
    for (i = 0; i < F->ns; i++) basis(P, I * F->w[i], ph + (size_t)i * P->n);
    return ph;
}

/* residues and D for fixed poles; c is MAXM x VF_MAXN */
static void residues(const Fdata *F, const Poles *P, double c[][VF_MAXN],
                     double *d)
{
    int N = P->n, N1 = N + 1, ns = F->ns, i, k, m;
    double complex *ph = phi_matrix(F, P);
    double *A = malloc(sizeof(double) * (size_t)2 * ns * N1);
    double *B = malloc(sizeof(double) * (size_t)2 * ns * F->m);
    double *X = malloc(sizeof(double) * (size_t)N1 * F->m);
    for (i = 0; i < ns; i++) {
        double *r1 = A + (size_t)(2 * i) * N1, *r2 = r1 + N1;
        for (k = 0; k < N; k++) {
            r1[k] = creal(ph[(size_t)i * N + k]);
            r2[k] = cimag(ph[(size_t)i * N + k]);
        }
        r1[N] = 1; r2[N] = 0;
        for (m = 0; m < F->m; m++) {
            B[(size_t)(2 * i) * F->m + m] = creal(F->h[m][i]);
            B[(size_t)(2 * i + 1) * F->m + m] = cimag(F->h[m][i]);
        }
    }
    lsq(A, 2 * ns, N1, B, F->m, X);
    for (m = 0; m < F->m; m++) {
        for (k = 0; k < N; k++) c[m][k] = X[(size_t)k * F->m + m];
        d[m] = X[(size_t)N * F->m + m];
    }
    free(ph); free(A); free(B); free(X);
}

static void model_eval(const Poles *P, double c[][VF_MAXN], const double *d,
                       int nm, double complex s, double complex *S)
{
    double complex phi[VF_MAXN];
    int m, k;
    basis(P, s, phi);
    for (m = 0; m < nm; m++) {
        double complex v = d[m];
        for (k = 0; k < P->n; k++) v += c[m][k] * phi[k];
        S[m] = v;
    }
}

static void fit_error(const Fdata *F, const Poles *P, double c[][VF_MAXN],
                      const double *d, int ndata, double *rms, double *mx)
{
    double complex S[MAXM];
    double sum = 0, e;
    int i, m, cnt = 0;
    *mx = 0;
    for (i = 0; i < F->ns; i++) {
        if (i >= ndata) break;
        model_eval(P, c, d, F->m, I * F->w[i], S);
        for (m = 0; m < F->m; m++) {
            e = cabs(S[m] - F->h[m][i]);
            sum += e * e;
            cnt++;
            if (e > *mx) *mx = e;
        }
    }
    *rms = cnt ? sqrt(sum / cnt) : 0;
}

/* largest singular value of a 1x1 or 2x2 matrix and its vectors */
static double sv_max(const double complex *S, int np, double complex *u,
                     double complex *v)
{
    double sig;
    if (np == 1) {
        sig = cabs(S[0]);
        v[0] = 1;
        u[0] = sig > 0 ? S[0] / sig : 1;
        return sig;
    } else {
        double g11 = creal(S[0] * conj(S[0]) + S[2] * conj(S[2]));
        double g22 = creal(S[1] * conj(S[1]) + S[3] * conj(S[3]));
        double complex g12 = conj(S[0]) * S[1] + conj(S[2]) * S[3];
        double h = 0.5 * (g11 - g22), lam, nv;
        lam = 0.5 * (g11 + g22) + sqrt(h * h + creal(g12 * conj(g12)));
        sig = sqrt(lam > 0 ? lam : 0);
        if (cabs(g12) > 1e-15 * (g11 + g22 + 1e-300)) {
            v[0] = g12; v[1] = lam - g11;
        } else if (g11 >= g22) { v[0] = 1; v[1] = 0; }
        else { v[0] = 0; v[1] = 1; }
        nv = sqrt(creal(v[0] * conj(v[0]) + v[1] * conj(v[1])));
        v[0] /= nv; v[1] /= nv;
        if (sig > 0) {
            u[0] = (S[0] * v[0] + S[1] * v[1]) / sig;
            u[1] = (S[2] * v[0] + S[3] * v[1]) / sig;
        } else { u[0] = 1; u[1] = 0; }
        return sig;
    }
}

static int dcmp(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

/* check grid: data, a wide logarithmic sweep and DC; returns the
   largest singular value and the local maxima above lim */
static double scan_wmax;
static double passivity_scan(const Fdata *F, const Poles *P,
                             double c[][VF_MAXN], const double *d,
                             double lim, double *viol, int *nviol, int maxv)
{
    int ng = F->ns + 801, i, n = 0;
    double *g = malloc(sizeof(double) * ng), *sg = malloc(sizeof(double) * ng);
    double smax = 0;
    for (i = 0; i < F->ns; i++) g[n++] = F->w[i];
    for (i = 0; i <= 800; i++) g[n++] = 1e-5 * pow(1e9, i / 800.0);
    qsort(g, n, sizeof *g, dcmp);
    for (i = 0; i < n; i++) {
        double complex S[MAXM], u[2], v[2];
        model_eval(P, c, d, F->m, I * g[i], S);
        sg[i] = sv_max(S, F->np, u, v);
        if (sg[i] > smax) { smax = sg[i]; scan_wmax = g[i]; }
    }
    /* s -> infinity: D */
    {
        double complex S[MAXM], u[2], v[2];
        int m;
        double sd;
        for (m = 0; m < F->m; m++) S[m] = d[m];
        sd = sv_max(S, F->np, u, v);
        if (sd > smax) smax = sd;
        if (sd > lim && *nviol < maxv) viol[(*nviol)++] = 1e12;
    }
    {
        double s0;
        double complex S[MAXM], u[2], v[2];
        model_eval(P, c, d, F->m, 0, S);
        s0 = sv_max(S, F->np, u, v);
        if (s0 > smax) smax = s0;
        if (s0 > lim && *nviol < maxv) viol[(*nviol)++] = 0;
    }
    /* local maxima only: an equality row per violating point would over-
       constrain the correction on nearly lossless data, where the largest
       singular value is close to 1 over the whole band */
    for (i = 0; i < n && *nviol < maxv; i++)
        if (sg[i] > lim && (i == 0 || sg[i] >= sg[i - 1]) &&
            (i == n - 1 || sg[i] > sg[i + 1]))
            viol[(*nviol)++] = g[i];
    free(g); free(sg);
    return smax;
}

/* both singular values of a 1x1 or 2x2 matrix, largest first, with
   their vectors (S v_i = sig_i u_i); returns how many */
static int sv_all(const double complex *S, int np, double *sig,
                  double complex u[2][2], double complex v[2][2])
{
    sig[0] = sv_max(S, np, u[0], v[0]);
    if (np == 1) return 1;
    v[1][0] = -conj(v[0][1]);
    v[1][1] = conj(v[0][0]);
    u[1][0] = S[0] * v[1][0] + S[1] * v[1][1];
    u[1][1] = S[2] * v[1][0] + S[3] * v[1][1];
    sig[1] = sqrt(creal(u[1][0] * conj(u[1][0]) + u[1][1] * conj(u[1][1])));
    if (sig[1] > 0) { u[1][0] /= sig[1]; u[1][1] /= sig[1]; }
    else { u[1][0] = -conj(u[0][1]); u[1][1] = conj(u[0][0]); }
    return 2;
}

/* passivity enforcement by residue perturbation (after Grivet-Talocia
   and Gustavsen): find the change dC of the residues and D that is
   smallest on the data (and, with a lower weight, out of the band, so
   that the model does not drift there) while every singular value of
   S(jw) above 1 is brought to `target`, linearised:
       sigma_i + Re(u_i^H dS v_i) = target.
   The objective is reduced to its triangular factor R (the same for all
   elements); the constraints are heavily weighted least-squares rows.
   A step that makes the worst singular value larger is halved. */
static int vf_debug;

static double enforce(const Fdata *F, const Poles *P, double c[][VF_MAXN],
                      double *d, int *iters)
{
    const double target = 0.9999, lim = 1.0;
    int N = P->n, N1 = N + 1, nu = F->m * N1, it, i, k, m;
    double smax, *R, *X, *viol, wmin = 1;
    int nv = 0;

    viol = malloc(sizeof(double) * VF_MAXV);
    for (i = 0; i < F->ns; i++)
        if (F->w[i] > 0 && F->w[i] < wmin) wmin = F->w[i];
    /* R of the weighted [Phi 1]: data, plus out-of-band points */
    {
        int nob = 0, nr, r = 0;
        double wo[400], *A, *v;
        double complex phi[VF_MAXN];
        for (i = 0; i < 400; i++) {
            double w = 1e-5 * pow(1e9, i / 399.0);
            if (w < 0.98 * wmin || w > 1.02) wo[nob++] = w;
        }
        nr = 2 * (F->ns + nob);
        A = malloc(sizeof(double) * (size_t)nr * N1);
        v = malloc(sizeof(double) * nr);
        for (i = 0; i < F->ns + nob; i++, r += 2) {
            double wt = i < F->ns ? 1.0 : 0.3;
            basis(P, I * (i < F->ns ? F->w[i] : wo[i - F->ns]), phi);
            for (k = 0; k < N; k++) {
                A[(size_t)r * N1 + k] = wt * creal(phi[k]);
                A[(size_t)(r + 1) * N1 + k] = wt * cimag(phi[k]);
            }
            A[(size_t)r * N1 + N] = wt;
            A[(size_t)(r + 1) * N1 + N] = 0;
        }
        qr_inplace(A, nr, N1, N1, v);
        R = calloc((size_t)N1 * N1, sizeof(double));
        for (i = 0; i < N1; i++)
            for (k = i; k < N1; k++) R[(size_t)i * N1 + k] = A[(size_t)i * N1 + k];
        free(A); free(v);
    }
    X = malloc(sizeof(double) * nu);
    *iters = 0;
    smax = passivity_scan(F, P, c, d, lim, viol, &nv, VF_MAXV);
    for (it = 0; it < 20 && smax > lim && nv > 0; it++) {
        int rows = F->m * N1 + 4 * nv, r = 0, half;
        double *A = calloc((size_t)rows * nu, sizeof(double));
        double *B = calloc(rows, sizeof(double));
        double c0[MAXM][VF_MAXN], d0[MAXM], wgt = 0, step = 1, snew = smax;
        (*iters)++;
        for (m = 0; m < F->m; m++)
            for (i = 0; i < N1; i++, r++)
                for (k = i; k < N1; k++)
                    A[(size_t)r * nu + m * N1 + k] = R[(size_t)i * N1 + k];
        for (i = 0; i < N1; i++) wgt += R[(size_t)i * N1 + i] * R[(size_t)i * N1 + i];
        wgt = 100.0 * sqrt(wgt / N1);
        for (i = 0; i < nv; i++) {
            double complex S[MAXM], u[2][2], v[2][2], phi[VF_MAXN];
            double sg[2];
            int jj, kk, q, nsv;
            if (viol[i] >= 1e12) {              /* s -> infinity */
                for (m = 0; m < F->m; m++) S[m] = d[m];
                for (k = 0; k < N; k++) phi[k] = 0;
            } else {
                model_eval(P, c, d, F->m, I * viol[i], S);
                basis(P, I * viol[i], phi);
            }
            nsv = sv_all(S, F->np, sg, u, v);
            /* nearly equal singular values (lossless data): the largest
               one of S + dS follows the Hermitian part of U^H dS V, so
               its off-diagonal term is held at zero too */
            if (nsv == 2 && sg[0] > target && sg[0] - sg[1] < 0.05) {
                int part;
                for (part = 0; part < 2; part++, r++) {
                    for (jj = 0; jj < 2; jj++)
                        for (kk = 0; kk < 2; kk++) {
                            double complex f1 = conj(u[0][jj]) * v[1][kk];
                            double complex f2 = u[1][jj] * conj(v[0][kk]);
                            double complex e;
                            m = jj * 2 + kk;
                            for (k = 0; k < N; k++) {
                                e = f1 * phi[k] + f2 * conj(phi[k]);
                                A[(size_t)r * nu + m * N1 + k] =
                                    wgt * (part ? cimag(e) : creal(e));
                            }
                            e = f1 + f2;
                            A[(size_t)r * nu + m * N1 + N] =
                                wgt * (part ? cimag(e) : creal(e));
                        }
                    B[r] = 0;
                }
            }
            for (q = 0; q < nsv; q++) {
                if (sg[q] <= target) continue;
                for (jj = 0; jj < F->np; jj++)
                    for (kk = 0; kk < F->np; kk++) {
                        double complex f = conj(u[q][jj]) * v[q][kk];
                        m = jj * F->np + kk;
                        for (k = 0; k < N; k++)
                            A[(size_t)r * nu + m * N1 + k] = wgt * creal(f * phi[k]);
                        A[(size_t)r * nu + m * N1 + N] = wgt * creal(f);
                    }
                B[r] = wgt * (target - sg[q]);
                r++;
            }
        }
        lsq(A, r, nu, B, 1, X);
        if (vf_debug) {
            double xm = 0, cm = 0, res = 0;
            int q2;
            for (m = 0; m < F->m; m++)
                for (k = 0; k < N1; k++) {
                    double cv = k < N ? c[m][k] : d[m];
                    if (fabs(X[m * N1 + k]) > xm) xm = fabs(X[m * N1 + k]);
                    if (fabs(cv) > cm) cm = fabs(cv);
                }
            for (q2 = F->m * N1; q2 < r; q2++) {
                double t = -B[q2];
                for (k = 0; k < nu; k++) t += A[(size_t)q2 * nu + k] * X[k];
                if (fabs(t) / wgt > res) res = fabs(t) / wgt;
            }
            fprintf(stderr, "vfit:   %d constraint rows, max|dC| %.3g (max|C| "
                    "%.3g), worst linear residual %.3g\n", r - F->m * N1, xm,
                    cm, res);
        }
        free(A); free(B);
        memcpy(c0, c, sizeof c0);
        memcpy(d0, d, sizeof d0);
        for (half = 0; half < 6; half++) {
            int nv2 = 0;
            for (m = 0; m < F->m; m++) {
                for (k = 0; k < N; k++) c[m][k] = c0[m][k] + step * X[m * N1 + k];
                d[m] = d0[m] + step * X[m * N1 + N];
            }
            snew = passivity_scan(F, P, c, d, lim, viol, &nv2, VF_MAXV);
            if (snew < smax || snew <= lim) { nv = nv2; break; }
            step *= 0.5;
        }
        if (vf_debug)
            fprintf(stderr, "vfit: passivity step %d: %d violation(s), "
                    "sigma %.6f -> %.6f (step %g) at w=%g\n", it + 1, nv, smax, snew,
                    step, scan_wmax);
        if (!(snew < smax || snew <= lim)) {     /* no progress: undo */
            memcpy(c, c0, sizeof c0);
            memcpy(d, d0, sizeof d0);
            break;
        }
        smax = snew;
    }
    free(X); free(R);
    smax = passivity_scan(F, P, c, d, 1e30, viol, &nv, 1);
    free(viol);
    return smax;
}

/* ------------------------------------------------------------------ */
/* driver                                                             */
/* ------------------------------------------------------------------ */
static void fit_order(const Fdata *F, int n, int ndata, Poles *P,
                      double c[][VF_MAXN], double *d, double *rms, double *mx)
{
    double wmin = 1.0;
    int i, it;
    Fdata G;
    const Fdata *R = F;
    for (i = 0; i < ndata; i++)
        if (F->w[i] > 0 && F->w[i] < wmin) wmin = F->w[i];
    if (wmin > 0.5) wmin = 0.5;
    if (wmin < 1e-4) wmin = 1e-4;
    start_poles(P, n, wmin);
    /* the poles are relocated on at most ~VF_RELOC samples (every k-th
       point, the last one and DC kept); the residues use all of them */
    if (F->ns > VF_RELOC) {
        int stride = (F->ns + VF_RELOC - 1) / VF_RELOC, j = 0, mm;
        G.np = F->np; G.m = F->m;
        G.w = malloc(sizeof(double) * F->ns);
        for (mm = 0; mm < F->m; mm++)
            G.h[mm] = malloc(sizeof(double complex) * F->ns);
        for (i = 0; i < F->ns; i++)
            if (i % stride == 0 || i == ndata - 1 || i >= ndata) {
                G.w[j] = F->w[i];
                for (mm = 0; mm < F->m; mm++) G.h[mm][j] = F->h[mm][i];
                j++;
            }
        G.ns = j;
        R = &G;
    }
    for (it = 0; it < 12 && n > 0; it++) {
        double complex *ph = phi_matrix(R, P);
        Poles old = *P;
        int ok = relocate(R, P, ph), k;
        double ch = 0;
        free(ph);
        if (!ok) { *P = old; break; }
        if (P->n != old.n) continue;
        for (k = 0; k < P->n; k++) {
            double r = cabs(P->p[k] - old.p[k]) / (cabs(old.p[k]) + 1e-12);
            if (r > ch) ch = r;
        }
        if (ch < 1e-6) break;
    }
    if (R == &G) {
        int mm;
        free(G.w);
        for (mm = 0; mm < F->m; mm++) free(G.h[mm]);
    }
    residues(F, P, c, d);
    fit_error(F, P, c, d, ndata, rms, mx);
    if (vf_debug)
        fprintf(stderr, "vfit: order %d: %d relocation(s), rms %.4g, max %.4g\n",
                n, it, *rms, *mx);
}

int vf_fit(const Dataset *ds, int order, VFModel *mo, char *err, int errlen)
{
    Fdata F;
    Poles P, best;
    double c[MAXM][VF_MAXN], d[MAXM], bc[MAXM][VF_MAXN], bd[MAXM];
    double ws, rms, mx, brms = 1e300, bmx = 0, sigd = 0, smag = 0;
    int np = ds->nports, i, j, k, m, ndata, adddc;
    static const int orders[] = { 0, 2, 4, 6, 8, 10, 12, 14, 16, 20, 24, 28, 32,
                                  40, 48, 56, 64, 80 };

    memset(mo, 0, sizeof *mo);
    vf_debug = getenv("XMDS_VFDEBUG") != NULL;
    if (np < 1 || np > VF_MAXP) {
        snprintf(err, errlen, "time-domain fit supports 1 or 2 ports");
        return 0;
    }
    ndata = ds->npts;
    ws = 2 * M_PI * ds->re[0][ndata - 1];
    if (ndata < 1 || ws <= 0) {
        snprintf(err, errlen, "too few frequency points for a fit");
        return 0;
    }
    adddc = ds->re[0][0] > 0;
    F.np = np;
    F.m = np * np;
    F.ns = ndata + adddc;
    F.w = malloc(sizeof(double) * F.ns);
    for (m = 0; m < F.m; m++) F.h[m] = malloc(sizeof(double complex) * F.ns);
    for (i = 0; i < ndata; i++) {
        F.w[i] = 2 * M_PI * ds->re[0][i] / ws;
        for (j = 0; j < np; j++)
            for (k = 0; k < np; k++) {
                int var = 1 + j * np + k;
                F.h[j * np + k][i] = ds->re[var][i] + I * ds->im[var][i];
            }
    }
    if (adddc) {                       /* DC: real part at fmin */
        F.w[ndata] = 0;
        for (m = 0; m < F.m; m++) F.h[m][ndata] = creal(F.h[m][0]);
    }
    for (i = 0; i < ndata; i++) {
        double complex S[MAXM], u[2], v[2];
        double s;
        for (m = 0; m < F.m; m++) {
            S[m] = F.h[m][i];
            if (cabs(S[m]) > smag) smag = cabs(S[m]);
        }
        s = sv_max(S, np, u, v);
        if (s > sigd) sigd = s;
    }
    if (smag < 1) smag = 1;     /* error tolerances are relative to S */

    if (order > 0) {
        if (order > VF_MAXN - 1) order = VF_MAXN - 1;
        if (order > ndata - 2) order = ndata - 2;
        if (order < 1) order = 1;
        fit_order(&F, order, ndata, &P, c, d, &rms, &mx);
        best = P; memcpy(bc, c, sizeof c); memcpy(bd, d, sizeof d);
        brms = rms; bmx = mx;
    } else {
        double prev = 1e300, prev2 = 1e300;
        for (i = 0; i < (int)(sizeof orders / sizeof *orders); i++) {
            int n = orders[i];
            if (n > 0 && n > ndata - 2) break;
            fit_order(&F, n, ndata, &P, c, d, &rms, &mx);
            if (rms < brms * 0.97) {     /* a real improvement */
                best = P; memcpy(bc, c, sizeof c); memcpy(bd, d, sizeof d);
                brms = rms; bmx = mx;
            }
            if (brms < 1e-4 * smag) break;
            /* converged: no gain over the last three orders */
            if (brms < 2e-3 * smag && rms > 0.8 * prev2) break;
            prev2 = prev;
            prev = rms;
        }
    }
    mo->sig_data = sigd;
    mo->passive = sigd <= 1.01;
    mo->scaled = 1;
    if (mo->passive) {
        double sm;
        if (vf_debug)
            fprintf(stderr, "vfit: chosen order %d, rms %.4g before passivity\n",
                    best.n, brms);
        sm = enforce(&F, &best, bc, bd, &mo->enforce_iter);
        if (sm > 1.0) {               /* last resort: scale */
            double f = 0.9999 / sm;
            mo->scaled = f;
            for (m = 0; m < F.m; m++) {
                bd[m] *= f;
                for (k = 0; k < best.n; k++) bc[m][k] *= f;
            }
            sm *= f;
        }
        mo->sig_fit = sm;
        fit_error(&F, &best, bc, bd, ndata, &brms, &bmx);
    } else {
        double viol[4];
        int nv = 0;
        mo->sig_fit = passivity_scan(&F, &best, bc, bd, 1e30, viol, &nv, 4);
    }

    /* back to rad/s */
    mo->nports = np;
    mo->n = best.n;
    mo->rms = brms;
    mo->smax = smag;
    mo->maxerr = bmx;
    for (k = 0; k < best.n; k++) {
        mo->kind[k] = best.kind[k];
        mo->pr[k] = creal(best.p[k]) * ws;
        mo->pi[k] = cimag(best.p[k]) * ws;
        for (m = 0; m < F.m; m++) mo->c[m][k] = bc[m][k] * ws;
    }
    for (m = 0; m < F.m; m++) mo->d[m] = bd[m];
    free(F.w);
    for (m = 0; m < F.m; m++) free(F.h[m]);
    return 1;
}
