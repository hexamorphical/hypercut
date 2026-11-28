/*
 This file is part of Livecut
 Copyright 2004 by Remy Muller.
 
 Livecut can be redistributed and/or modified under the terms of the
 GNU General Public License, as published by the Free Software Foundation;
 either version 2 of the License, or (at your option) any later version.
 
 Livecut is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 
 You should have received a copy of the GNU General Public License
 along with Livecut; if not, visit www.gnu.org/licenses or write to the
 Free Software Foundation, Inc., 59 Temple Place, Suite 330, 
 Boston, MA 02111-1307 USA
 */

#ifndef LIVECUT_COMB_H
#define LIVECUT_COMB_H

#include "BBCutter.h"
#include <cstdint>
#include "DelayLine.h"
#include "FirstOrderLowpass.h"
#include "NoteTuning.h"

inline float clip(float x)
{
  return std::max(std::min(x, 1.f), -1.f);
}

class Comb : public BBCutListener
{
public:
  enum Type
  {
    FeedForward=0,
    FeedBack
  };
  
	Comb();
  
	virtual void OnBlock(long bar, long sd);
	virtual void OnCut(long cut, long numcuts);
  
	void SetMinDelay(float v);
	void SetMaxDelay(float v);
	void SetType(long v);
	void SetFeedBack(float v);
	void SetSampleRate(float v);
	float GetDelayMs() const { return sr > 0.f ? delay * 1000.f / sr : 0.f; }
	void SetOn(bool v);
	// delay tuning: each slice's delay snaps to the period of the nearest note of the scale (mask 0 = off)
	void SetTuning(uint16_t pitchClasses, double refA4) { tuneMask = pitchClasses; tuneRef = refA4; }
  
	inline void tick(float &out1,float &out2, const float in1, const float in2)
	{
		if(on)
		{
			if(type==FeedForward) // feedforward
			{
				out1 = 0.5f*(in1+dl1.tick(in1)); 
				out2 = 0.5f*(in2+dl2.tick(in2));
			} 
			else // feedback
			{
				// need delay interpolation
				dl1.set_delay(lp.LastOut());
				dl2.set_delay(lp.LastOut());
				lp.tick(delay);
				out1 = clip((0.99f-feedback)*in1 + feedback*dl1.lastOut()); 
				dl1.tick(out1);
				out2 = clip((0.99f-feedback)*in2 + feedback*dl2.lastOut()); 
				dl2.tick(out2);
			}
		} 
		else
		{
			out1 = in1;
			out2 = in2;
		}
	}
    // Random state, saved and restored by Freeze so the frozen loop picks the same values each pass.
	uint32_t GetRandState() const { return randState; }
	void SetRandState(uint32_t v) { randState = v; }

private:
	float mindelay,maxdelay,startdelay,enddelay;//ms
	DelayLine dl1,dl2;
	float sr;
	float feedback;
	float delay;
	FirstOrderLowpass lp;
	bool on;
	long type;
	uint16_t tuneMask = 0;
	double tuneRef = 440.0;
	// own xorshift32 generator (not rand()): Freeze can snapshot and restore it
	uint32_t randState = 0x6C8E9CF5u;
	float rnd(float a, float b)
	{
		randState ^= randState << 13;
		randState ^= randState >> 17;
		randState ^= randState << 5;
		return a + (b - a) * (float(randState >> 8) / float(1u << 24));
	}
};

#endif
