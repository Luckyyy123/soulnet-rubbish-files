#pragma once

static inline double rf_distance_squared(const float* a,const float* b)
{
    const double x=(double)a[0]-b[0], y=(double)a[1]-b[1], z=(double)a[2]-b[2];
    return x*x+y*y+z*z;
}
static inline int rf_throw_too_far(const float* peer,const float* local,const float* reported_second)
{
    const double squared_limit=3.0*3.0;
    return rf_distance_squared(peer,local)>squared_limit ||
           rf_distance_squared(reported_second,local)>squared_limit;
}
