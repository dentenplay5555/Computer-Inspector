// finds dashboard texts that are defined twice, or in one language only: node tests/texts_check.js
const fs=require('fs');const s=fs.readFileSync('dashboard/index.html','utf8');const js=[...s.matchAll(/<script(?![^>]*src)[^>]*>([\s\S]*?)<\/script>/g)].map(m=>m[1]).join('\n');
const seen={th:{},en:{}};const grab=(l,src)=>{let o;try{o=Function('esc','lang','fmtDur','labelOf','T','t','return ('+src+')')(x=>x,'en',x=>x,x=>x,{},()=>({}))}catch(e){return console.log('skip',l,e.message)};for(const k in o){(seen[l][k]=seen[l][k]||[]).push(String(o[k]).slice(0,50))}};
const body=(i)=>{let d=0,q=null;for(let j=i;j<js.length;j++){const c=js[j];if(q){if(c=='\\')j++;else if(c==q)q=null;continue}if('"\'`'.includes(c)){q=c;continue}if(c=='/'&&js[j+1]=='/'){j=js.indexOf('\n',j);continue}if(c=='{')d++;if(c=='}'&&!--d)return js.slice(i,j+1)}};
for(const m of js.matchAll(/Object\.assign\(TXT\.(th|en), \{/g))grab(m[1],body(m.index+m[0].length-1));
const i=js.search(/const TXT = \{/);for(const l of['th','en']){const m=new RegExp('\\n    '+l+': \\{').exec(js.slice(i));grab(l,body(i+m.index+m[0].length-1))}
for(const l of['th','en'])for(const k in seen[l])if(seen[l][k].length>1)console.log(l,k,JSON.stringify(seen[l][k]));
const a=Object.keys(seen.th),b=Object.keys(seen.en);console.log(a.length,b.length,'only th:',a.filter(k=>!seen.en[k]).join(),'only en:',b.filter(k=>!seen.th[k]).join());
