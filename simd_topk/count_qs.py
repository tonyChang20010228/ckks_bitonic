"""Operation counts and local timing of the CKKS-tested corrected quick-select filter (exp/ckks_fullenc/ckks_fullenc.py, run unchanged).
  python3 count_qs.py --kout 128 [--maxb 0]     same arguments as ckks_fullenc.py; --maxb 0 leaves out the scatter step
Note: that script stops at the selector matrix W; moving distances and labels with W is not included."""
import os,runpy,sys
import openfhe,count_ops as CO
gen=openfhe.GenCryptoContext
openfhe.GenCryptoContext=lambda p:CO.Count(gen(p))
d=os.path.join(os.path.dirname(os.path.abspath(__file__)),"..","exp","ckks_fullenc");sys.path.insert(0,d)
sys.argv[0]=os.path.join(d,"ckks_fullenc.py");runpy.run_path(sys.argv[0],run_name="__main__")
c=CO.CUR[0].c;print("COUNTS",{k:sum(v[k] for v in c.values()) for k in("boot","rot","mult_ct","mult_pt","mult_scalar","add")})
