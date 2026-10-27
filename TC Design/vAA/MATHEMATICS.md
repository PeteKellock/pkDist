# Mathematics — frozen simulator version

## 1. Polynomial + sinusoid

\[
s(x)=x+a_2x^2+a_3x^3+a_4x^4+a_5x^5+D\sin(2\pi Fx+\phi)
\]

Phase \(\phi\) is converted from degrees to radians.

## 2. Clipping amount

\[
c=\sqrt C,\qquad C\in[0,1]
\]

## 3. Clipping threshold

\[
T=1-0.95R,\qquad R\in[0,1]
\]

## 4. Blend with hard clipping

\[
q(x)=\max(-T,\min(T,s(x)))
\]

\[
y(x)=(1-c)s(x)+cq(x)
\]

## 5. Optional DC-offset removal

When checked, calculate the mean from the two-cycle sine output:

\[
\mu=\frac1{10001}\sum_{i=0}^{10000}
y\left(\sin\left(\frac{4\pi i}{10000}\right)\right)
\]

\[
y_{\mathrm{DC}}(x)=y(x)-\mu
\]

When unchecked:

\[
y_{\mathrm{DC}}(x)=y(x)
\]

## 6. Optional normalization

\[
P=\max_{x\in[-1,1]}|y_{\mathrm{DC}}(x)|
\]

\[
G=\begin{cases}
1/P & \text{if Normalize is on and }P>0\\
1 & \text{otherwise}
\end{cases}
\]

\[
y_{\mathrm{final}}(x)=G\,y_{\mathrm{DC}}(x)
\]

## 7. Waveform

\[
w(u)=G\,y_{\mathrm{DC}}(\sin(4\pi u)),\qquad 0\leq u\leq1
\]

This makes the sampled waveform's mean zero when DC removal is enabled. Normalization by a positive gain preserves that zero mean.
