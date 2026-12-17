#include "fo/FacadeOptimizer.hpp"

#include "clipper2/clipper.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace fo {

using namespace Clipper2Lib;

static const int kPrecision = 3;   // 0,001 мм

double RingArea (const Ring& r)
{
	double a = 0;
	const size_t n = r.size ();
	for (size_t i = 0; i < n; ++i) {
		const Vec2& p = r[i];
		const Vec2& q = r[(i + 1) % n];
		a += p.x * q.y - q.x * p.y;
	}
	return a * 0.5;
}

double PolyArea (const PolygonWithHoles& p)
{
	double a = std::fabs (RingArea (p.outer));
	for (const Ring& h : p.holes)
		a -= std::fabs (RingArea (h));
	return a;
}

void Bounds (const PolygonWithHoles& p, double& minU, double& minV, double& maxU, double& maxV)
{
	minU = minV = std::numeric_limits<double>::max ();
	maxU = maxV = -std::numeric_limits<double>::max ();
	for (const Vec2& q : p.outer) {
		minU = std::min (minU, q.x); maxU = std::max (maxU, q.x);
		minV = std::min (minV, q.y); maxV = std::max (maxV, q.y);
	}
}

static PathD ToPath (const Ring& r, bool wantPositive)
{
	PathD path;
	path.reserve (r.size ());
	for (const Vec2& p : r)
		path.push_back (PointD (p.x, p.y));
	const double a = RingArea (r);
	if ((a > 0) != wantPositive)
		std::reverse (path.begin (), path.end ());
	return path;
}

static Ring ToRing (const PathD& path)
{
	Ring r;
	r.reserve (path.size ());
	for (const PointD& p : path)
		r.push_back ({ p.x, p.y });
	return r;
}

static PathsD ToPaths (const std::vector<PolygonWithHoles>& polys)
{
	PathsD paths;
	for (const PolygonWithHoles& p : polys) {
		if (p.outer.size () < 3)
			continue;
		paths.push_back (ToPath (p.outer, true));
		for (const Ring& h : p.holes)
			if (h.size () >= 3)
				paths.push_back (ToPath (h, false));
	}
	return paths;
}

static void CollectTree (const PolyPathD& node, std::vector<PolygonWithHoles>& out)
{
	for (size_t i = 0; i < node.Count (); ++i) {
		const PolyPathD* outer = node.Child (i);
		PolygonWithHoles poly;
		poly.outer = ToRing (outer->Polygon ());
		if (RingArea (poly.outer) < 0)
			std::reverse (poly.outer.begin (), poly.outer.end ());
		for (size_t j = 0; j < outer->Count (); ++j) {
			const PolyPathD* hole = outer->Child (j);
			Ring h = ToRing (hole->Polygon ());
			if (RingArea (h) > 0)
				std::reverse (h.begin (), h.end ());
			poly.holes.push_back (h);
			CollectTree (*hole, out);     // острови всередині отворів
		}
		if (PolyArea (poly) > 1.0)       // < 1 мм² — шум
			out.push_back (poly);
	}
}

std::vector<PolygonWithHoles> ClipRect (const std::vector<PolygonWithHoles>& regions,
										double x0, double y0, double x1, double y1)
{
	std::vector<PolygonWithHoles> out;
	if (x1 - x0 <= 0 || y1 - y0 <= 0)
		return out;
	ClipperD c (kPrecision);
	c.AddSubject (ToPaths (regions));
	PathsD clip { PathD { PointD (x0, y0), PointD (x1, y0), PointD (x1, y1), PointD (x0, y1) } };
	c.AddClip (clip);
	PolyTreeD tree;
	c.Execute (ClipType::Intersection, FillRule::NonZero, tree);
	CollectTree (tree, out);
	return out;
}

std::vector<PolygonWithHoles> UnionRegions (const std::vector<PolygonWithHoles>& polys)
{
	std::vector<PolygonWithHoles> out;
	ClipperD c (kPrecision);
	c.AddSubject (ToPaths (polys));
	PolyTreeD tree;
	c.Execute (ClipType::Union, FillRule::NonZero, tree);
	CollectTree (tree, out);
	return out;
}

Vec3 ToXYZ (const Face& f, double u, double v, double offset)
{
	return { f.origin.x + u * f.U.x + v * f.V.x + offset * f.N.x,
			 f.origin.y + u * f.U.y + v * f.V.y + offset * f.N.y,
			 f.origin.z + u * f.U.z + v * f.V.z + offset * f.N.z };
}

} // namespace fo
