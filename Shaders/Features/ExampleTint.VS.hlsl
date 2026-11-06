struct Output {float4 position:SV_POSITION;};
Output main(uint id:SV_VertexID){Output o;float2 p=float2((id<<1)&2,id&2);o.position=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;}
